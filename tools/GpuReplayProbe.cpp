#include "capture/DxgiCapture.hpp"
#include "replay/ReplayFramePipeline.hpp"
#include "capture/CaptureManager.hpp"
#include "capture/FramePacer.hpp"
#include "graphics/TextureSaver.hpp"
#include "graphics/CursorRenderer.hpp"
#include <chrono>
#include <thread>
#include <algorithm>
#include "replay/ReplayEngine.hpp"
#include "diagnostics/Logger.hpp"
#include <QCoreApplication>
#include <QThread>
#include <dxgi1_2.h>
#include <cstdio>
using Microsoft::WRL::ComPtr;
static double cpuSeconds()
{
    FILETIME creation{}, exit{}, kernel{}, user{};
    GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user);
    auto ticks = [](FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) + t.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 1e7;
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    dr::logging::initialize(QStringLiteral("out/bench-logs"));
    const bool hybrid = app.arguments().contains("--hybrid");
    const bool legacy = app.arguments().contains("--legacy");
    const bool idle = app.arguments().contains("--idle");
    dr::ReplayFramePipeline pipeline;
    dr::ReplayEngine engine;
    dr::ReplayEngineConfig config;
    config.size = app.arguments().contains("--720p") ? QSize(1280,720) : QSize(1920,1080);
    config.fps = app.arguments().contains("--30fps") ? 30 : 60;
    config.bitrateKbps = 10000;
    if (app.arguments().contains("--hevc")) config.codec = "hevc";
    if (app.arguments().contains("--av1")) config.codec = "av1";
    const bool resume = app.arguments().contains("--resume");
    const bool automatic = app.arguments().contains("--auto");
    const bool qsv = app.arguments().contains("--qsv");
    config.preferredEncoder = automatic ? QString() : qsv ? QStringLiteral("h264_qsv")
                                                          : QStringLiteral("h264_nvenc");
    config.captureVendorId = hybrid ? 0x8086 : 0x10de;
    const bool stress = app.arguments().contains("--stress");
    const int duration = stress ? 36 : 6;
    config.bufferSeconds = stress ? 5 : 10;
    if (stress) config.memoryLimitBytes = 8 * 1024 * 1024;
    const bool cursor = !app.arguments().contains("--no-cursor");
    QString error;
    if (app.arguments().contains("--desktop")) {
        // Exercise the real primary monitor without persisting any screen content.
        dr::CaptureManager capture;
        capture.setFrameRateLimit(config.fps);
        capture.setBeforeAcquire([&] { capture.setFrameRateLimit(engine.captureFps()); pipeline.beforeAcquire(engine); });
        capture.setFrameCallback([&](const dr::CaptureFrame& f) {
            const auto before = pipeline.busy();
            pipeline.submit(engine, f, true);
            engine.reportCapturePressure(pipeline.busy() != before);
        });
        const auto start = [&] {
            return capture.start({}, &error, [&](const dr::MonitorInfo& monitor, QString* reason) {
                config.captureVendorId = monitor.adapterVendorId;
                return engine.start(config, reason);
            });
        };
        if (app.arguments().contains("--restart")) {
            if (!start()) { std::printf("First start failed: %s\n", qPrintable(error)); return 10; }
            QThread::msleep(1500);
            capture.stop();
            if (!engine.stats().packetCount) { std::puts("Empty first session"); return 11; }
            engine.stop();
            pipeline = {};
            std::puts("First session stopped, restarting DXGI and encoder");
        }
        if (!start()) { std::printf("Start failed: %s\n", qPrintable(error)); return 10; }
        std::printf("Encoder=%s\n", qPrintable(engine.encoderName()));
        QThread::msleep(1000);
        const auto initial = engine.stats().packetCount;
        const double startCpu = cpuSeconds();
        QThread::msleep(6000);
        const double cpu = cpuSeconds() - startCpu;
        const auto count = engine.stats().packetCount - initial;
        capture.stop();
        std::printf("Capture state=%s error=%s frames=%llu\n", qPrintable(capture.stateText()),
                    qPrintable(capture.lastError()), capture.stats().frames);
        std::printf("DESKTOP cpuSeconds=%.3f NV12=%llu busy=%llu software=%llu packets=%zu error=%s\n",
                    cpu, pipeline.converted(), pipeline.busy(), pipeline.softwareFrames(), count,
                    qPrintable(engine.lastError()));
        const bool ok = count && engine.isRunning() && capture.stats().frames && capture.lastError().isEmpty();
        engine.stop();
        return ok && engine.stats().memoryBytes == 0 ? 0 : 11;
    }
    if (!engine.start(config,&error)) { std::printf("Start failed: %s\n",qPrintable(error)); return 6; }
    std::printf("Encoder=%s\n", qPrintable(engine.encoderName()));
    if (qsv && !engine.encoderName().endsWith("_qsv")) return 14;
    ComPtr<IDXGIFactory1> factory; if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 1;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    for (UINT i=0;;++i) {
        ComPtr<IDXGIAdapter1> adapter; if (factory->EnumAdapters1(i,&adapter)==DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{}; adapter->GetDesc1(&desc); std::printf("Adapter vendor=%04x luid=%08x_%08x\n",
            desc.VendorId, unsigned(desc.AdapterLuid.HighPart), unsigned(desc.AdapterLuid.LowPart));
        if (desc.VendorId!=(hybrid ? 0x8086 : 0x10de)) continue;
        if (SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                        nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context))) break;
    }
    if (!device) { std::puts("Requested adapter unavailable"); return 2; }
    D3D11_TEXTURE2D_DESC d{}; d.Width=1920; d.Height=1080; d.MipLevels=1; d.ArraySize=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count=1; d.Usage=D3D11_USAGE_DEFAULT;
    d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    dr::CaptureFrame frame; frame.device=device; frame.deviceContext=context; frame.hasNewImage=true;
    if (FAILED(device->CreateTexture2D(&d,nullptr,&frame.texture))) return 3;
    ComPtr<ID3D11RenderTargetView> view; if (FAILED(device->CreateRenderTargetView(frame.texture.Get(),nullptr,&view))) return 4;
    const float color[]={1,0,0,1}; context->ClearRenderTargetView(view.Get(),color);
    frame.cursorVisible=cursor; frame.cursorPosition={80,80}; frame.cursorImage=QImage(24,24,QImage::Format_ARGB32); frame.cursorImage.fill(Qt::white);
    dr::TextureReader reader;
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    auto submit = [&](int i) {
        frame.cursorPosition.x = 80 + (i * 4) % 1600;
        if (stress) {
            // Moving high-detail texture exercises bitrate, trimming and queueing.
            static std::vector<uint32_t> noise;
            if (noise.empty()) {
                noise.resize(size_t(d.Width) * (d.Height + 256));
                uint32_t seed = 123;
                for (auto& pixel : noise) {
                    seed = seed * 1664525u + 1013904223u;
                    pixel = seed | 0xff000000u;
                }
            }
            context->UpdateSubresource(frame.texture.Get(), 0, nullptr,
                noise.data() + size_t((i * 3) % 256) * d.Width, d.Width * 4, 0);
        }
        if (hybrid && legacy) {
            auto image = reader.read(device.Get(),context.Get(),frame.texture.Get(),&error);
            if (image.isNull()) return false;
            dr::drawCursor(image,frame.cursorImage,{},QPoint(frame.cursorPosition.x,80));
            if (config.size != image.size()) image = image.scaled(config.size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            engine.submitFrame(image);
            return true;
        }
        pipeline.beforeAcquire(engine);
        pipeline.submit(engine, frame, true);
        return engine.isRunning() && pipeline.softwareFrames() == 0;
    };
    if (!submit(0)) { std::printf("Initial frame failed: %s\n", qPrintable(error)); return 7; }
    QThread::msleep(40);
    pipeline.beforeAcquire(engine);
    QThread::msleep(460);
    const auto start = Clock::now();
    const double cpuStart = cpuSeconds();
    const auto initial = engine.stats();
    const auto initialFresh = engine.freshFrames();
    dr::FramePacer pacer;
    for (int i = 1; i <= config.fps * duration; ++i) {
        pacer.waitUntil(start + std::chrono::nanoseconds(i * 1000000000LL / config.fps));
        auto before = Clock::now();
        if (!idle && (!resume || i > config.fps * 3) && !submit(i)) { std::printf("Submit failed: %s\n",qPrintable(error)); return 7; }
        times.push_back(std::chrono::duration<double, std::milli>(Clock::now()-before).count());
        if (stress && i % (config.fps * 4) == 0) {
            const auto stats = engine.stats();
            std::printf("t=%d ring=%.2f MiB duration=%.2f evicted=%llu pts=%lld\n",
                i / config.fps, stats.memoryBytes / 1048576.0, stats.durationSeconds,
                stats.evictedPackets, stats.lastPts);
            if (!engine.saveSnapshot(2.0, QStringLiteral("out/bench-stress.mp4"), &error)) return 16;
        }
    }
    const double elapsed = std::chrono::duration<double>(Clock::now()-start).count();
    const double cpu = cpuSeconds() - cpuStart;
    std::sort(times.begin(),times.end());
    const auto finalStats = engine.stats();
    const auto packets = finalStats.packetCount + finalStats.evictedPackets
        - initial.packetCount - initial.evictedPackets;
    std::printf("BENCH hybrid=%d legacy=%d idle=%d elapsed=%.3f cpuSeconds=%.3f cpuPct=%.2f submitP95ms=%.3f encodedFps=%.2f\n",
        hybrid,legacy,idle,elapsed,cpu,100*cpu/elapsed/GetActiveProcessorCount(ALL_PROCESSOR_GROUPS),
        times[times.size()*95/100],packets/elapsed);
    std::printf("Fresh input frames encoded=%llu\n", engine.freshFrames() - initialFresh);
    std::printf("Encoded packets=%zu\n", packets);
    if (stress && (!finalStats.evictedPackets || finalStats.durationSeconds < 2.0
                   || finalStats.durationSeconds > config.bufferSeconds
                   || finalStats.memoryBytes > config.memoryLimitBytes)) return 17;
    if (!hybrid && engine.encoderName().endsWith("_nvenc")) {
        std::printf("Direct D3D11=%d, busy=%llu\n", engine.gpuCandidate(), pipeline.busy());
        if (!engine.gpuCandidate()) return 15;
    }
    if (idle && (packets > 12u * duration
                 || finalStats.durationSeconds < duration - 0.6)) return 19;
    if (resume && engine.freshFrames() - initialFresh < config.fps * 2.8) return 20;
    if (hybrid && !legacy && engine.encoderName().endsWith("_qsv") && engine.gpuCandidate()) {
        std::printf("Direct QSV=1, busy=%llu\n", pipeline.busy());
    } else if (hybrid && !legacy) {
        std::printf("Delivered=%llu busy=%llu\n", pipeline.converted(), pipeline.busy());
        if (!pipeline.converted()) return 12;
    }
    if (!engine.isRunning()) { std::printf("Encoder stopped: %s\n",qPrintable(engine.lastError())); return 8; }
    if (!engine.saveSnapshot(2.0,QStringLiteral("out/bench-replay.mp4"),&error)) {
        std::printf("Save failed: %s\n",qPrintable(error)); return 9;
    }
    engine.stop();
    if (engine.stats().memoryBytes != 0) return 18;
    std::puts("GPU replay saved to out/bench-replay.mp4");
    dr::logging::shutdown(); return 0;
}
