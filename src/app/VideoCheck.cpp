#include "app/Application.hpp"
#ifdef DR_HAS_ENCODING
#include "capture/FramePacer.hpp"
#include "graphics/D3D11Context.hpp"
#include "replay/ReplayEngine.hpp"
#include <d3d11_4.h>
#include <QScopeGuard>
#include <array>
#endif

namespace dr {
#ifdef DR_HAS_ENCODING
namespace {
// Exercise the regular color converter, frame queue and encoder, without
// opening a desktop duplication session, an audio device or an output file.
QVariantMap measure(const MonitorInfo& monitor, std::stop_token stop)
{
    using namespace std::chrono;
    const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) return {};
    auto release = qScopeGuard([] { CoUninitialize(); });
    QString error;
    auto d3d = D3D11Context::create(monitor, &error);
    if (!d3d || monitor.resolution.isEmpty()) return {};
    Microsoft::WRL::ComPtr<ID3D11Multithread> protection;
    if (FAILED(d3d->context()->QueryInterface(IID_PPV_ARGS(&protection)))) return {};
    protection->SetMultithreadProtected(TRUE);
    const auto native = monitor.resolution;
    if (qint64(native.width()) * native.height() > 9000000) return {};
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, 2> textures;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = native.width();
    desc.Height = native.height();
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.Usage = D3D11_USAGE_DEFAULT;
    {
        QImage pattern(native, QImage::Format_RGB32);
        if (pattern.isNull()) return {};
        for (int n = 0; n < 2; ++n) {
            for (int y = 0; y < native.height(); ++y) {
                auto* pixels = reinterpret_cast<QRgb*>(pattern.scanLine(y));
                for (int x = 0; x < native.width(); ++x) {
                    const int u = x + n * 16;
                    pixels[x] = qRgb(u & 255, (y + n * 8) & 255, ((u ^ y) / 4) & 255);
                }
            }
            D3D11_SUBRESOURCE_DATA init{pattern.constBits(), UINT(pattern.bytesPerLine()), 0};
            if (FAILED(d3d->device()->CreateTexture2D(&desc, &init, &textures[n]))) return {};
        }
    }
    const bool full = native.width() >= 1920 && native.height() >= 1080;
    const bool hd = native.width() >= 1280 && native.height() >= 720;
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    const bool lowMemory = GlobalMemoryStatusEx(&memory) && memory.ullAvailPhys < 1536ULL * 1024 * 1024;
    for (int pass = lowMemory ? 2 : 0; pass < 3 && !stop.stop_requested(); ++pass) {
        ReplayEngineConfig cfg;
        cfg.captureVendorId = monitor.adapterVendorId;
        cfg.fps = pass == 0 ? 60 : pass == 1 ? 45 : 30;
        if (monitor.refreshRateHz >= 24 && monitor.refreshRateHz < cfg.fps - 1) continue;
        const int resolution = full && pass < 2 ? 2 : hd ? 1 : 0;
        cfg.size = resolution == 2 ? QSize(1920,1080) : resolution == 1 ? QSize(1280,720) : native;
        if (cfg.size.width() % 2 || cfg.size.height() % 2) return {};
        cfg.bitrateKbps = resolution == 2 ? (pass ? 12000 : 16000) : pass == 2 ? 6000 : 9000;
        cfg.maxBitrateKbps = cfg.bitrateKbps * 2;
        cfg.profile = PerformanceProfile::Adaptive;
        cfg.memoryLimitBytes = 32 * 1024 * 1024;
        cfg.bufferSeconds = 3;
        ReplayFramePipeline pipeline;
        ReplayEngine engine;
        if (!engine.start(cfg, &error, d3d->device())) continue;
        if (engine.encoderName() == "libx264" && pass < 2) { pass = 1; continue; }

        CaptureFrame frame;
        frame.device = d3d->device();
        frame.deviceContext = d3d->context();
        frame.hasNewImage = true;
        FramePacer pacer;
        const auto start = FramePacer::Clock::now();
        const int warmup = cfg.fps / 2;
        const int count = cfg.fps * 2;
        bool complete = false;
        uint64_t baseline = 0;
        for (int i = 0; i <= count && !stop.stop_requested() && engine.isRunning(); ++i) {
            const auto deadline = start + nanoseconds(i * 1000000000LL / cfg.fps);
            pacer.waitUntil(deadline);
            if (FramePacer::Clock::now() - deadline > milliseconds(250)) break;
            if (i == warmup) baseline = engine.freshFrames();
            if (i == count) { complete = true; break; }
            frame.captureTimeNs = duration_cast<nanoseconds>(FramePacer::Clock::now().time_since_epoch()).count();
            frame.texture = textures[i % 2];
            pipeline.beforeAcquire(engine);
            pipeline.submit(engine, frame, false);
        }
        if (stop.stop_requested()) return {};
        const auto frames = engine.freshFrames() - baseline;
        if (!complete || !engine.isRunning() || engine.encoderRestarts() || frames * 100 < (count - warmup) * 90
            || engine.stats().packetCount == 0) continue;
        const auto name = engine.encoderName();
        return {{"monitor", monitor.id}, {"encoder", name}, {"resolution", resolution},
                {"width", cfg.size.width()}, {"height", cfg.size.height()}, {"fps", cfg.fps},
                {"bitrate", cfg.bitrateKbps / 1000}, {"measured", qRound(frames * double(cfg.fps) / (count - warmup))}};
    }
    return {};
}
}
#endif

void Application::checkVideo(const QString& monitorId)
{
    if (m_videoCheck.value("running").toBool()) return;
    MonitorInfo monitor;
    if (!MonitorManager::resolve(monitorId, MonitorManager::enumerate(), &monitor)) {
        m_videoCheck = {{"failed", true}};
        emit videoCheckChanged();
        return;
    }
#ifdef DR_HAS_ENCODING
    m_videoCheck = {{"running", true}};
    emit videoCheckChanged();
    m_videoWorker = std::jthread([this, monitor](std::stop_token stop) {
        QVariantMap result;
        try { result = measure(monitor, stop); }
        catch (...) { result.clear(); }
        QMetaObject::invokeMethod(this, [this, result, cancelled = stop.stop_requested()] {
            m_videoCheck = result;
            if (cancelled) m_videoCheck.clear();
            else if (result.isEmpty()) m_videoCheck.insert("failed", true);
            emit videoCheckChanged();
        }, Qt::QueuedConnection);
    });
#else
    m_videoCheck = {{"failed", true}};
    emit videoCheckChanged();
#endif
}
}
