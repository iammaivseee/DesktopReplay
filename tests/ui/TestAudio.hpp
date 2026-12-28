#pragma once
#include "audio/RecordingAudio.hpp"
#include "replay/SnapshotExporter.hpp"
#include <QProcess>
#include <QCoreApplication>
#include <cmath>

namespace fixture {
// Both generated signals stay in the temporary files. Playback in the harness is muted.
inline bool movie(const QString& path, const std::vector<dr::ReplayPacketPtr>& video,
                  const dr::VideoStreamInfo& info, bool separate, int gain)
{
    dr::ReplayBuffer desktop(1, 48000, false), voice(1, 48000, false);
    QString error;
    dr::AudioEncoderConfig cfg;
    cfg.onPacket = [&](const AVPacket& p) { desktop.push(p, 0, 1); };
    auto primary = dr::AudioEncoder::create(cfg, &error);
    cfg.onPacket = [&](const AVPacket& p) { voice.push(p, 0, 1); };
    auto mic = separate ? dr::AudioEncoder::create(cfg, &error) : nullptr;
    if (!primary || (separate && !mic)) return false;
    const auto audio = primary->streamInfo();
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> a(960), b(960);
    for (int n = 0; n < 300; ++n) {
        for (int i = 0; i < 480; ++i) {
            a[2*i] = a[2*i+1] = 0.04f * std::sin(6.28318530718 * 600 * i / 48000);
            b[2*i] = b[2*i+1] = 0.03f * std::sin(6.28318530718 * 1000 * i / 48000);
        }
        if (!mixer.push(0, a.data(), 480, 2, 48000, n*480, 1.0f)
            || !mixer.push(1, b.data(), 480, 2, 48000, n*480, 1.0f)) return false;
        auto tracks = mixer.readSeparate(n*480, 480);
        float peak = 0;
        if (!dr::encodeRecordingAudio(tracks, true, gain, 480, 2, 48000, n*480,
                                      *primary, mic.get(), peak, &error)) return false;
    }
    if (!primary->finish(&error) || (mic && !mic->finish(&error))) return false;
    return dr::exportSnapshot(video, info, desktop.snapshotFromPts(0), audio, 0, path,
        path.endsWith(".mkv") ? "matroska" : "mp4", &error, voice.snapshotFromPts(0));
}

inline QByteArray decode(const QString& file, int track, int ms = 500)
{
    QProcess decoder;
    decoder.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
        {"-nostdin","-v","error","-ss",QString::number(ms / 1000.0),"-i",file,
         "-map",QString("0:a:%1").arg(track),"-t","0.2","-ar","48000","-ac","1","-f","f32le","pipe:1"});
    if (!decoder.waitForFinished(10000) || decoder.exitCode() != 0) return {};
    return decoder.readAllStandardOutput();
}

inline double level(const QByteArray& raw, int frequency)
{
    if (raw.size() < 4800 * 4) return -1;
    double x = 0, y = 0;
    for (int i = 0; i < 4800; ++i) {
        float v;
        std::memcpy(&v, raw.constData() + 4*i, 4);
        const auto angle = 6.28318530718 * i * frequency / 48000;
        x += v * std::cos(angle);
        y += v * std::sin(angle);
    }
    return std::hypot(x,y) / 2400;
}
}
