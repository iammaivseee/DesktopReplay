// Opt-in hardware integration test. Only captures the synthetic child window.
// Audio samples stay in memory and only the test frequency is measured.
#include "capture/CaptureManager.hpp"
#include "graphics/TextureSaver.hpp"
#include "audio/WasapiLoopback.hpp"
#include "replay/ReplayEngine.hpp"
#include "replay/ReplayFramePipeline.hpp"
#include "diagnostics/Logger.hpp"
#include <QApplication>
#include <QProcess>
#include <QWidget>
#include <QTimer>
#include <QPainter>
#include <QThread>
#include <QElapsedTimer>
#include <mmsystem.h>
#include <cmath>
#include <cstdio>

class Pattern : public QWidget {
public:
    int tick = 0;
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(20,180,60));
        p.fillRect((tick * 5) % width(), 5, 24, 24, Qt::white);
    }
};

static int child(QApplication& app)
{
    Pattern pattern;
    pattern.setAttribute(Qt::WA_ShowWithoutActivating);
    pattern.setWindowTitle("DesktopReplay capture test");
    pattern.resize(384, 240);
    pattern.show();
    QTimer animation;
    QObject::connect(&animation, &QTimer::timeout, &pattern, [&] {
        if (++pattern.tick == 60) pattern.resize(480, 270);
        pattern.update();
    });
    animation.start(32);
    QTimer::singleShot(20000, &app, &QCoreApplication::quit);
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
    HWAVEOUT wave{};
    std::vector<short> samples(48000 * 2);
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i] = short(24 * std::sin(6.28318530718 * 1000 * (i / 2) / 48000.0));
    WAVEHDR buffer{};
    buffer.lpData = reinterpret_cast<char*>(samples.data());
    buffer.dwBufferLength = DWORD(samples.size() * sizeof(short));
    buffer.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
    buffer.dwLoops = 20;
    if (waveOutOpen(&wave, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) return 2;
    if (waveOutPrepareHeader(wave, &buffer, sizeof(buffer)) || waveOutWrite(wave, &buffer, sizeof(buffer))) return 3;
    int result = app.exec();
    waveOutReset(wave);
    waveOutUnprepareHeader(wave, &buffer, sizeof(buffer));
    waveOutClose(wave);
    return result;
}

static double signalFor(DWORD pid, bool exclude)
{
    dr::AudioCaptureConfig cfg;
    cfg.processId = pid;
    cfg.excludeProcess = exclude;
    cfg.synthesizeSilence = false;
    QElapsedTimer clock;
    clock.start();
    dr::WasapiLoopback input;
    QString error;
    double peak = 0;
    int blocks = 0;
    int timely = 0;
    if (!input.start(cfg, [&]() {return clock.nsecsElapsed();},
        [&](const float* data, int frames, int channels, int rate, int64_t timestamp) {
            const auto delay = clock.nsecsElapsed() - timestamp;
            if (delay > -10000000 && delay < 150000000) ++timely;
            double x = 0, y = 0;
            for (int i = 0; i < frames; ++i) {
                double phase = 6.28318530718 * 1000 * i / rate;
                x += data[i*channels] * std::cos(phase);
                y += data[i*channels] * std::sin(phase);
            }
            if (frames >= rate / 200) {
                ++blocks;
                peak = std::max(peak, 2 * std::hypot(x,y) / frames);
            }
        }, &error)) {
        std::printf("Audio activation failed: %s\n", qPrintable(error));
        return -1;
    }
    QThread::msleep(1000);
    const bool running = input.isRunning();
    input.stop();
    std::printf("exclude=%d blocks=%d signal=%.7f running=%d\n", exclude, blocks, peak, running);
    std::printf("timely blocks=%d\n", timely);
    return running && (exclude || timely >= 50) ? peak : -1;
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (app.arguments().contains("--child")) return child(app);
    dr::logging::initialize(QStringLiteral("out/bench-logs"));
    QProcess process;
    process.start(app.applicationFilePath(), {"--child"});
    if (!process.waitForStarted(4000)) return 4;
    dr::AppWindow target;
    for (int i = 0; i < 50 && !target.pid; ++i) {
        QThread::msleep(100);
        for (const auto& w : dr::appWindows())
            if (w.pid == process.processId() && w.caption == "DesktopReplay capture test") target = w;
    }
    if (!target.valid()) return 5;
    dr::ReplayEngine replay;
    dr::ReplayFramePipeline pipeline;
    dr::TextureReader reader;
    dr::CaptureManager capture;
    capture.setFrameRateLimit(30);
    capture.setBeforeAcquire([&] { pipeline.beforeAcquire(replay); });
    int matches = 0;
    UINT firstWidth = 0;
    bool resized = false;
    capture.setFrameCallback([&](const dr::CaptureFrame& f) {
        D3D11_TEXTURE2D_DESC desc{};
        f.texture->GetDesc(&desc);
        if (!firstWidth) firstWidth = desc.Width;
        resized |= desc.Width != firstWidth;
        if (matches < 2 || (resized && matches < 4)) {
            QString error;
            auto image = reader.read(f.device.Get(), f.deviceContext.Get(), f.texture.Get(), &error);
            if (!image.isNull()) {
                auto c = image.pixelColor(image.width()/2, image.height()/2);
                if (c.green() > 120 && c.red() < 90 && c.blue() < 120) ++matches;
            }
        }
        pipeline.submit(replay, f, false);
    });
    QString error;
    if (!capture.startWindow(target, false, &error, [&](const dr::MonitorInfo& monitor,
        ID3D11Device* device, QString* why) {
        dr::ReplayEngineConfig config;
        config.captureVendorId = monitor.adapterVendorId;
        config.size = QSize(384, 240);
        config.bitrateKbps = 1500;
        config.systemAudioEnabled = true;
        config.audioPid = target.pid;
        config.audioProcessName = "Synthetic child";
        return replay.start(config, why, device);
    })) {
        std::printf("Capture start failed: %s\n", qPrintable(error));
        return 6;
    }
    QThread::msleep(500);
    double included = signalFor(target.pid, false);
    double excluded = signalFor(target.pid, true);
    QThread::msleep(2400);
    process.terminate();
    process.waitForFinished(3000);
    for (int i = 0; i < 30 && capture.isRunning(); ++i) QThread::msleep(100);
    const bool stopped = !capture.isRunning();
    capture.stop();
    auto stats = replay.stats();
    std::printf("frames=%llu matches=%d resized=%d closed=%d packets=%zu restarts=%llu\n",
        capture.stats().frames, matches, resized, stopped, stats.packetCount, replay.encoderRestarts());
    std::vector<dr::ReplayPacketPtr> video, audio;
    dr::VideoStreamInfo videoInfo;
    dr::AudioStreamInfo audioInfo;
    int64_t audioStart = 0;
    const bool snapshot = replay.createSnapshotWithAudio(2, &video, &videoInfo, &audio, &audioInfo,
                                                         &audioStart, &error);
    std::printf("snapshot=%d video=%zu audio=%zu active=%d\n", snapshot, video.size(), audio.size(), replay.audioActive());
    const bool ok = snapshot && audio.size() > 70 && replay.audioActive() && matches == 4 && resized && stopped && stats.packetCount > 30 && !replay.encoderRestarts();
    replay.stop();
    if (!ok) return 7;
    return included > 0.00005 && excluded >= 0 && excluded < included * 0.3 ? 0 : 8;
}
