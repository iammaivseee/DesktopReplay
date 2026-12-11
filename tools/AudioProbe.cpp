#include "audio/AudioDeviceManager.hpp"
#include "replay/ReplayEngine.hpp"
#include "replay/SnapshotExporter.hpp"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QImage>
#include <QTextStream>
#include <thread>
#include <chrono>

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOptions({
        {"list", "List audio input devices without recording."},
        {"microphone", "Include microphone capture."},
        {"no-system", "Disable system audio."},
        {"input", "Explicit microphone endpoint id.", "id"},
        {"seconds", "Recording duration (1..30).", "seconds", "5"},
        {"out", "Destination MP4.", "path", "out/audio-probe.mp4"}
    });
    parser.process(app);
    QTextStream out(stdout);
    if (parser.isSet("list")) {
        for (const auto& device : dr::enumerateAudioInputs())
            out << device.id << " | " << device.name << (device.isDefault ? " [default]" : "") << '\n';
        return 0;
    }
    bool ok = false;
    const int seconds = parser.value("seconds").toInt(&ok);
    if (!ok || seconds < 1 || seconds > 30) return 2;
    dr::ReplayEngineConfig config;
    config.size = QSize(320, 180);
    config.preferredEncoder = QStringLiteral("libx264");
    config.bitrateKbps = 1000;
    config.systemAudioEnabled = !parser.isSet("no-system");
    config.microphoneEnabled = parser.isSet("microphone");
    config.microphoneDeviceId = parser.value("input");
    dr::ReplayEngine engine;
    QString error;
    if (!engine.start(config, &error)) { out << error << '\n'; return 3; }
    out << "System: " << engine.audioActive() << " " << engine.audioDeviceName()
        << "\nMicrophone: " << engine.microphoneActive() << " " << engine.microphoneDeviceName() << '\n';
    out.flush();
    if ((config.microphoneEnabled && !engine.microphoneActive())
        || (config.systemAudioEnabled && !engine.audioActive())) return 4;
    QImage frame(config.size, QImage::Format_ARGB32);
    frame.fill(Qt::darkBlue);
    engine.submitFrame(frame);
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    std::vector<dr::ReplayPacketPtr> video, audio;
    dr::VideoStreamInfo videoInfo;
    dr::AudioStreamInfo audioInfo;
    int64_t audioStart = 0;
    if (!engine.createSnapshotWithAudio(seconds, &video, &videoInfo, &audio, &audioInfo, &audioStart, &error)
        || !dr::exportSnapshot(video, videoInfo, audio, audioInfo, audioStart,
                               parser.value("out"), QStringLiteral("mp4"), &error)) {
        out << error << '\n'; return 5;
    }
    out << "Exported " << video.size() << " video and " << audio.size() << " audio packets.\n";
    return audio.empty() ? 6 : 0;
}
