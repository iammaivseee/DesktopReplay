#include "capture/DxgiCapture.hpp"
#include "audio/WasapiLoopback.hpp"
#include "replay/SnapshotExporter.hpp"
#include <cmath>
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
#include <psapi.h>
#include <cstdio>
extern "C" {
#include <libavcodec/packet.h>
}
using Microsoft::WRL::ComPtr;
static double cpuSeconds()
{
    FILETIME creation{}, exit{}, kernel{}, user{};
    GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user);
    auto ticks = [](FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) + t.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 1e7;
}

// These scenarios fit in the ten-second history. A restart can leave
// a perfectly decodable tail while losing the beginning of the recording.
static bool verifySession(const char* label, dr::ReplayEngine& engine,
                          const dr::ReplayFramePipeline& pipeline, int fps, double minimumSeconds,
                          uint64_t expectedRejected = 0)
{
    std::vector<dr::ReplayPacketPtr> packets;
    dr::VideoStreamInfo info;
    QString error;
    if (!engine.createSnapshot(10, &packets, &info, &error) || packets.empty()) {
        std::printf("%s snapshot error: %s\n", label, qPrintable(error));
        return false;
    }
    const auto first = packets.front()->packet->pts;
    const auto* last = packets.back()->packet;
    const auto end = last->pts + std::max<int64_t>(1, last->duration);
    int64_t previous = first;
    int64_t maxGap = 0;
    for (size_t i = 1; i < packets.size(); ++i) {
        const auto pts = packets[i]->packet->pts;
        if (pts <= previous) return false;
        maxGap = std::max(maxGap, pts - previous);
        previous = pts;
    }
    std::printf("%s pts=%lld..%lld maxGap=%lld fp16=%llu rejected=%llu restarts=%llu software=%llu\n",
                label, first, end, maxGap, pipeline.fp16Frames(), pipeline.rejectedFrames(),
                engine.encoderRestarts(), pipeline.softwareFrames());
    return engine.isRunning() && engine.lastError().isEmpty() && !engine.encoderRestarts()
        && pipeline.rejectedFrames() == expectedRejected && packets.front()->keyframe
        && first == 0 && end >= minimumSeconds * fps && maxGap <= (fps * 3 + 3) / 4;
}

// Stand-in endpoints driven by the same monotonic clock as the live mixer.
// No process or microphone handle is opened in endurance mode.
struct EnduranceInput final : dr::AudioInput {
    dr::AudioDataCallback callback;
    std::function<int64_t()> now;
    float samples[960]{};
    int64_t next = 0;
    bool start(const dr::AudioCaptureConfig& config, std::function<int64_t()> clock,
               dr::AudioDataCallback send, QString*) override
    {
        const int hz = config.microphone ? 1000 : config.processId == 202 ? 1400 : 600;
        for (int i=0; i<480; ++i)
            samples[2*i] = samples[2*i+1] = float(.03*std::sin(6.28318530718*hz*i/48000));
        callback = std::move(send);
        now = std::move(clock);
        next = now();
        return true;
    }
    void tick()
    {
        const auto limit = now();
        if (limit-next > 200000000) next = limit;
        while (next <= limit) {
            callback(samples,480,2,48000,next);
            next += 10000000;
        }
    }
    void stop() override { callback = {}; }
    bool isRunning() const override { return bool(callback); }
    QString deviceName() const override { return "Synthetic"; }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    dr::logging::initialize(QStringLiteral("out/bench-logs"));
    const bool hybrid = app.arguments().contains("--hybrid");
    const bool legacy = app.arguments().contains("--legacy");
    const bool idle = app.arguments().contains("--idle");
    const bool formatSwitch = app.arguments().contains("--format-switch");
    const bool copySource = app.arguments().contains("--copy-source");
    const bool rejectShort = app.arguments().contains("--brief-unsupported");
    const bool startFp16 = app.arguments().contains("--start-fp16");
    if (formatSwitch && (idle || legacy || app.arguments().contains("--stress") ||
                         app.arguments().contains("--resume") || app.arguments().contains("--desktop"))) return 22;
    dr::ReplayFramePipeline pipeline;
    const auto index = app.arguments().indexOf("--endurance-minutes");
    const int minutes = index < 0 ? 0 : app.arguments().value(index+1).toInt();
    if (index >= 0 && (minutes < 1 || minutes > 480 || app.arguments().contains("--desktop"))) return 41;
    std::vector<EnduranceInput*> inputs;
    dr::ReplayEngine::InputFactory audioFactory;
    if (minutes) audioFactory = [&inputs] {
        auto endpoint = std::make_unique<EnduranceInput>();
        inputs.push_back(endpoint.get());
        return endpoint;
    };
    dr::ReplayEngine engine(audioFactory);
    dr::ReplayEngineConfig config;
    config.size = app.arguments().contains("--720p") ? QSize(1280,720) : QSize(1920,1080);
    config.fps = app.arguments().contains("--30fps") ? 30 : app.arguments().contains("--45fps") ? 45 : 60;
    if (app.arguments().contains("--economy")) config.profile = dr::PerformanceProfile::Economy;
    if (app.arguments().contains("--adaptive")) config.profile = dr::PerformanceProfile::Adaptive;
    config.bitrateKbps = 10000;
    if (app.arguments().contains("--hevc")) config.codec = "hevc";
    if (app.arguments().contains("--av1")) config.codec = "av1";
    const bool resume = app.arguments().contains("--resume");
    const bool automatic = app.arguments().contains("--auto");
    const bool qsv = app.arguments().contains("--qsv");
    config.preferredEncoder = automatic ? QString() : qsv ? QStringLiteral("h264_qsv")
                                                          : QStringLiteral("h264_nvenc");
    const bool amd = app.arguments().contains("--amd");
    if (amd) config.preferredEncoder = "h264_amf";
    config.captureVendorId = amd ? 0x1002 : hybrid ? 0x8086 : 0x10de;
    const bool stress = app.arguments().contains("--stress");
    const bool pressure = app.arguments().contains("--pressure");
    const bool hour = minutes || app.arguments().contains("--hour");
    if (minutes) {
        config.mergeAudio = false;
        config.systemAudioEnabled = config.microphoneEnabled = true;
        config.audioPid = 101;
        config.chatPid = 202;
    }
    if (hour && (stress || pressure || idle || resume || formatSwitch || app.arguments().contains("--desktop"))) return 35;
    const int duration = minutes ? minutes*60 : hour ? 3660 : pressure ? 26 : stress ? (app.arguments().contains("--soak") ? 180 : 36) : resume ? 8 : 6;
    const bool dirty = app.arguments().contains("--dirty");
    const bool duplicates = app.arguments().contains("--duplicates");
    const bool moveRefresh = app.arguments().contains("--move-refresh");
    const bool refreshShape = moveRefresh || app.arguments().contains("--refresh-shape");
    const bool changeShape = app.arguments().contains("--change-shape");
    if (refreshShape && (stress || !app.arguments().contains("--pointer-only") || duplicates)) return 33;
    if ((dirty || duplicates) && (stress || resume || formatSwitch || idle || legacy)) return 24;
    config.bufferSeconds = stress ? 5 : 10;
    if (stress) config.memoryLimitBytes = 8 * 1024 * 1024;
    const bool cursor = !app.arguments().contains("--no-cursor");
    const bool outside = app.arguments().contains("--cursor-outside");
    const bool edge = app.arguments().contains("--cursor-edge");
    const bool pointerOnly = app.arguments().contains("--pointer-only") && !stress && cursor;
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
            if (!capture.start({}, &error, [&](const dr::MonitorInfo& monitor, ID3D11Device* device, QString* reason) {
                config.captureVendorId = monitor.adapterVendorId;
                return engine.start(config, reason, device);
            })) return false;
            // A sleeping secondary GPU can take longer than the entire first
            // measurement to wake. Never count that wait as recorded history.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!engine.stats().packetCount && engine.isRunning() && capture.isRunning()
                   && std::chrono::steady_clock::now() < deadline) QThread::msleep(20);
            if (engine.stats().packetCount) return true;
            error = QStringLiteral("No initial packet within startup window. %1 %2")
                        .arg(capture.lastError(), engine.lastError());
            return false;
        };
        if (app.arguments().contains("--restart")) {
            if (!start()) { std::printf("First start failed: %s\n", qPrintable(error)); return 10; }
            QThread::msleep(1500);
            capture.stop();
            if (!capture.stats().frames || !capture.lastError().isEmpty()
                || !verifySession("First", engine, pipeline, config.fps, 0.6)) return 11;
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
        capture.stop();
        const auto finalCount = engine.stats().packetCount;
        const auto count = finalCount > initial ? finalCount - initial : 0;
        std::printf("Capture state=%s error=%s frames=%llu\n", qPrintable(capture.stateText()),
                    qPrintable(capture.lastError()), capture.stats().frames);
        std::printf("DESKTOP cpuSeconds=%.3f NV12=%llu busy=%llu software=%llu packets=%zu error=%s\n",
                    cpu, pipeline.converted(), pipeline.busy(), pipeline.softwareFrames(), count,
                    qPrintable(engine.lastError()));
        const bool ok = count && capture.stats().frames && capture.lastError().isEmpty()
            && verifySession("Desktop", engine, pipeline, config.fps, 5.5);
        engine.stop();
        return ok && engine.stats().memoryBytes == 0 ? 0 : 11;
    }
    ComPtr<IDXGIFactory1> factory; if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 1;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    for (UINT i=0;;++i) {
        ComPtr<IDXGIAdapter1> adapter; if (factory->EnumAdapters1(i,&adapter)==DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{}; adapter->GetDesc1(&desc); std::printf("Adapter vendor=%04x luid=%08x_%08x\n",
            desc.VendorId, unsigned(desc.AdapterLuid.HighPart), unsigned(desc.AdapterLuid.LowPart));
        if (desc.VendorId!=config.captureVendorId) continue;
        if (SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                        nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context))) break;
    }
    if (!device) { std::puts("Requested adapter unavailable"); return 2; }
    if (!engine.start(config,&error,legacy ? nullptr : device.Get())) { std::printf("Start failed: %s\n",qPrintable(error)); return 6; }
    std::printf("Encoder=%s\n", qPrintable(engine.encoderName()));
    if ((qsv && !engine.encoderName().endsWith("_qsv")) || (amd && !engine.encoderName().endsWith("_amf"))) return 14;
    D3D11_TEXTURE2D_DESC d{}; d.Width=1920; d.Height=1080; d.MipLevels=1; d.ArraySize=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count=1; d.Usage=D3D11_USAGE_DEFAULT;
    d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    dr::CaptureFrame frame; frame.device=device; frame.deviceContext=context; frame.hasNewImage=true;
    if (FAILED(device->CreateTexture2D(&d,nullptr,&frame.texture))) return 3;
    ComPtr<ID3D11RenderTargetView> view; if (FAILED(device->CreateRenderTargetView(frame.texture.Get(),nullptr,&view))) return 4;
    const float color[]={1,0,0,1}; context->ClearRenderTargetView(view.Get(),color);
    frame.cursorVisible=cursor; frame.cursorPosition={80,80}; frame.cursorImage=QImage(24,24,QImage::Format_ARGB32); frame.cursorImage.fill(Qt::white);
    if (app.arguments().contains("--pool-check")) {
        dr::Nv12Reader pool;
        std::vector<std::shared_ptr<ID3D11Texture2D>> held;
        bool busy = false;
        const QSize size(1920,1080);
        for (int i=0; i<6; ++i) {
            auto slot=pool.convert(frame,frame.texture.Get(),size,busy,&error);
            if (!slot || busy) return 41;
            held.push_back(std::move(slot));
        }
        if (!pool.saturated(context.Get(),size,size) || pool.saturated(context.Get(),QSize(1280,720),size)) return 42;
        held.pop_back();
        if (pool.saturated(context.Get(),size,size) || !pool.convert(frame,frame.texture.Get(),size,busy,&error)) return 43;
        std::puts("NV12 pool: saturation and reuse OK");
    }
    const auto bgra = frame.texture;
    ComPtr<ID3D11Texture2D> fp16, unsupported;
    if (formatSwitch) {
        if (rejectShort) {
            auto bad = d;
            bad.Format = DXGI_FORMAT_R8_UNORM;
            if (FAILED(device->CreateTexture2D(&bad, nullptr, &unsupported))) return 22;
        }
        auto hdr = d;
        hdr.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (copySource) hdr.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(device->CreateTexture2D(&hdr, nullptr, &fp16))) return 22;
        ComPtr<ID3D11RenderTargetView> hdrView;
        if (FAILED(device->CreateRenderTargetView(fp16.Get(), nullptr, &hdrView))) return 22;
        const float green[] = {0.0f, 0.5f, 0.0f, 1.0f};
        context->ClearRenderTargetView(hdrView.Get(), green);
    }
    dr::TextureReader reader;
    if (dirty) {
        // Read pixels back only in this preflight, outside the timed section.
        dr::GpuFrameComposer composer;
        bool busy = false;
        auto draw = [&]() {
            composer.invalidateBackground();
            auto composed = composer.compose(frame, {1920, 1080}, true, &busy, &error);
            return composed ? reader.read(device.Get(), context.Get(), composed.get(), &error) : QImage();
        };
        auto first = draw();
        if (first.isNull() || first.pixelColor(81, 81).red() < 240 || first.pixelColor(81, 81).green() < 240) return 25;
        frame.cursorPosition.x = 150;
        frame.changedArea = QRect(400, 400, 2, 2);
        D3D11_BOX patch{400, 400, 0, 402, 402, 1};
        const uint32_t blue[] = {0xff0000ff, 0xff0000ff, 0xff0000ff, 0xff0000ff};
        context->UpdateSubresource(frame.texture.Get(), 0, &patch, blue, 8, 0);
        auto second = draw();
        if (second.isNull() || second.pixelColor(81, 81).green() > 5
            || second.pixelColor(151, 81).green() < 240 || second.pixelColor(400, 400).blue() < 240
            || composer.partialFrames() != 1) return 26;
        composer.invalidateBackground(); // Skipped frame: partial data must be ignored.
        context->ClearRenderTargetView(view.Get(), color);
        auto third = draw();
        if (third.isNull() || third.pixelColor(400, 400).blue() > 5 || composer.partialFrames() != 1) return 27;
    }
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    if (hour) times.reserve(size_t(config.fps)*duration);
    auto submit = [&](int i) {
        frame.hasNewImage = (!pointerOnly && !duplicates) || i == 0;
        if (dirty) frame.changedArea = QRect(400, 400, 64, 64);
        if (formatSwitch) {
            // A short interruption followed by sustained FP16. Return to SDR
            // on a pointer event to exercise stale cursor/background handling.
            const bool hdr = (startFp16 && i < config.fps / 2)
                || (i >= config.fps && i < config.fps + 4)
                || (i >= 2 * config.fps && i < 5 * config.fps);
            frame.hasNewImage = !pointerOnly || !i || frame.texture.Get() != (hdr ? fp16.Get() : bgra.Get());
            frame.texture = hdr ? fp16 : bgra;
            if (rejectShort && i >= config.fps && i < config.fps + 4)
                frame.texture = unsupported;
        }
        frame.cursorPosition.x = (duplicates || (refreshShape && !moveRefresh)) ? 80 : 80 + (i * 4) % 1600;
        if (refreshShape) {
            // Simulate fresh DXGI shape buffers, including real changes at a fixed position.
            frame.cursorImage = QImage(24,24,QImage::Format_ARGB32);
            frame.cursorImage.fill(changeShape && (i/config.fps)%2 ? Qt::black : Qt::white);
        }
        if (outside) frame.cursorPosition.x += 1920;
        if (edge) frame.cursorPosition.x = (i / config.fps) % 2 ? 1936 : 1912;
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
    auto nextCapture = start;
    const bool saveUnderLoad = pressure && app.arguments().contains("--save-load");
    int nextSave = 4;
    int lowest = config.fps;
    for (int i = 1; i <= config.fps * duration; ++i) {
        pacer.waitUntil(start + std::chrono::nanoseconds(i * 1000000000LL / config.fps));
        auto before = Clock::now();
        if (pressure) {
            const int limit = engine.captureFps();
            lowest = std::min(lowest, limit);
            if (!(i % config.fps))
                std::printf("second=%d external=%.1f total=%.1f target=%d\n", i / config.fps, engine.externalGpuLoad(), engine.totalGpuLoad(), limit);
            if (before + std::chrono::milliseconds(1) < nextCapture) continue;
            const auto period = std::chrono::nanoseconds(1000000000LL / limit);
            nextCapture = (before - nextCapture >= period ? before : nextCapture) + period;
        }
        if (!idle && (!resume || i > config.fps * (duration - 3)) && !submit(i)) { std::printf("Submit failed: %s\n",qPrintable(error)); return 7; }
        times.push_back(std::chrono::duration<double, std::milli>(Clock::now()-before).count());
        if (minutes) {
            if (inputs.size()!=3 || !engine.chatActive() || !engine.microphoneActive() || !engine.audioActive()) return 42;
            for (auto* endpoint : inputs) endpoint->tick();
            if ((i + 2*config.fps) % (60*config.fps)==0 && !engine.markMoment()) return 43;
            if (i % (60*config.fps)==0) {
                std::vector<dr::ReplayPacketPtr> video, audio, mic, chat;
                dr::VideoStreamInfo v;
                dr::AudioStreamInfo a;
                int64_t startPts = 0;
                if (!engine.createSnapshotWithAudio(4, &video, &v, &audio, &a, &startPts, &error, &mic, &chat)
                    || audio.empty() || mic.empty() || chat.empty()) return 44;
                const auto marks = engine.markersFor(video);
                const auto minute = i / (60*config.fps);
                const auto path = QString("out/endurance-%1.mp4").arg(minute==1 || minute%60==0 ? minute : 0);
                if (marks.size()!=1 || !dr::exportSnapshot(video,v,audio,a,startPts,path,"mp4",&error,mic,chat,marks)) return 45;
            }
        }
        if (hour && i % (60*config.fps)==0) {
            const auto stats = engine.stats();
            PROCESS_MEMORY_COUNTERS_EX memory{};
            if (!GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),
                                      sizeof(memory))) return 36;
            std::printf("minute=%d privateMiB=%.3f ringMiB=%.3f packets=%zu evicted=%llu seconds=%.2f restarts=%llu\n",
                i / (60*config.fps), memory.PrivateUsage/1048576.0, stats.memoryBytes/1048576.0,
                size_t(stats.packetCount), stats.evictedPackets, stats.durationSeconds, engine.encoderRestarts());
            std::fflush(stdout);
            if (!stats.evictedPackets || stats.durationSeconds < 6.0
                || stats.durationSeconds > config.bufferSeconds + 0.1 || engine.encoderRestarts()) return 37;
        }
        if ((stress || saveUnderLoad) && i >= config.fps * nextSave) {
            nextSave += 4;
            const auto stats = engine.stats();
            if (app.arguments().contains("--soak")) {
                const bool shrink = i / (config.fps * 4) % 2;
                engine.setBufferLimits(shrink ? 4 : 5, (shrink ? 6 : 8) * 1024 * 1024);
                if (engine.encoderRestarts() || !stats.packetCount || stats.memoryBytes > config.memoryLimitBytes) return 28;
            }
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
    std::printf("External 3D load=%.2f%% (negative if unavailable)\n", engine.externalGpuLoad());
    if (!hybrid && (amd || engine.encoderName().endsWith("_nvenc"))) {
        std::printf("Direct D3D11=%d, busy=%llu\n", engine.gpuCandidate(), pipeline.busy());
        if (!engine.gpuCandidate()) return 15;
    }
    if (pressure) {
        if (saveUnderLoad && nextSave <= duration) return 38;
        std::printf("Minimum target=%d final=%d restarts=%llu\n", lowest, engine.captureFps(), engine.encoderRestarts());
        if (engine.encoderRestarts() || finalStats.durationSeconds < 6.0) return 31;
    }
    if (dirty) {
        std::printf("Partial frames=%llu\n", pipeline.partialFrames());
        if (!pipeline.partialFrames()) return 29;
    }
    if ((duplicates || (outside && pointerOnly)) && engine.freshFrames() != initialFresh) return 30;
    std::printf("Cursor uploads=%llu\n",pipeline.cursorUploads());
    if (moveRefresh && engine.freshFrames()-initialFresh < 330) return 39;
    if (moveRefresh && !hybrid && pipeline.cursorUploads()!=uint64_t(changeShape ? duration+1 : 1)) return 40;
    if (refreshShape && !moveRefresh) {
        const auto updates = engine.freshFrames() - initialFresh;
        if (changeShape ? (updates < 5 || updates > 6) : updates != 0) return 34;
    }
    if (edge && pointerOnly && engine.freshFrames()-initialFresh < 3) return 32;
    if (pointerOnly) {
        std::printf("Cursor region copies=%llu\n", pipeline.cursorRegionCopies());
        if (!outside && !edge && !refreshShape && !pipeline.cursorRegionCopies()) return 21;
    }
    if (idle) {
        std::vector<dr::ReplayPacketPtr> frozen;
        dr::VideoStreamInfo info;
        if (!engine.createSnapshot(10, &frozen, &info, &error) || frozen.empty()) return 19;
        const auto* last = frozen.back()->packet;
        const double end = double(last->pts + last->duration) / config.fps;
        std::printf("Still snapshot end=%.3fs\n", end);
        if (packets > 8u * duration || end < duration || end > duration + 1.0) return 19;
    }
    if (resume && engine.freshFrames() - initialFresh < config.fps * 2.8) return 20;
    if (hybrid && !legacy && engine.encoderName().endsWith("_qsv") && engine.gpuCandidate()) {
        std::printf("Direct QSV=1, busy=%llu\n", pipeline.busy());
    } else if (hybrid && !legacy) {
        std::printf("Delivered=%llu busy=%llu\n", pipeline.converted(), pipeline.busy());
        if (!pipeline.converted()) return 12;
    }
    if (!engine.isRunning()) { std::printf("Encoder stopped: %s\n",qPrintable(engine.lastError())); return 8; }
    if (formatSwitch && (!verifySession("Switch", engine, pipeline, config.fps, duration - 0.5, rejectShort ? 4 : 0)
        || pipeline.fp16Frames() < 3u * config.fps || finalStats.durationSeconds < duration - 0.5 || finalStats.firstPts != 0
        || engine.freshFrames() - initialFresh < config.fps * (duration - 0.5))) return 23;
    if (!engine.saveSnapshot(formatSwitch ? 10.0 : 2.0,QStringLiteral("out/bench-replay.mp4"),&error)) {
        std::printf("Save failed: %s\n",qPrintable(error)); return 9;
    }
    engine.stop();
    if (engine.stats().memoryBytes != 0) return 18;
    std::puts("GPU replay saved to out/bench-replay.mp4");
    dr::logging::shutdown(); return 0;
}
