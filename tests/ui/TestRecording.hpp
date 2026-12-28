#pragma once
#include "audio/WasapiLoopback.hpp"
#include "replay/ReplayEngine.hpp"
#include "replay/ReplaySelection.hpp"
#include "TestAudio.hpp"
#include <QTemporaryDir>
#include <QThread>

namespace fixture {
// Use the actual capture callbacks, mixer thread, AAC encoders and export paths.
// Only the two device endpoints and the video frames are synthetic.
struct ToneInput final : dr::AudioInput {
    bool start(const dr::AudioCaptureConfig& config, std::function<int64_t()> clock,
               dr::AudioDataCallback callback, QString*) override
    {
        ++starts;
        now = std::move(clock);
        send = std::move(callback);
        for (int i=0; i<480; ++i)
            samples[i*2] = samples[i*2+1] = float(0.03*std::sin(6.28318530718*(config.microphone ? 1000 : 600)*i/48000));
        return true;
    }
    void tick() { send(samples,480,2,48000,now()); }
    void stop() override { send = {}; }
    bool isRunning() const override { return bool(send); }
    QString deviceName() const override { return "Synthetic"; }
    int starts = 0;
    float samples[960]{};
    dr::AudioDataCallback send;
    std::function<int64_t()> now;
};

inline int recordingModes()
{
    QTemporaryDir tmp;
    if (!tmp.isValid()) return 1;
    std::vector<ToneInput*> inputs;
    dr::ReplayEngine engine([&]{
        auto endpoint = std::make_unique<ToneInput>();
        inputs.push_back(endpoint.get());
        return endpoint;
    });
    dr::ReplayEngineConfig cfg;
    cfg.size = QSize(320,180);
    cfg.gopSeconds = 1;
    cfg.preferredEncoder = "libx264";
    cfg.systemAudioEnabled = cfg.microphoneEnabled = true;
    cfg.mergeAudio = false;
    cfg.microphoneVolume = 200;
    QString error;
    if (!engine.start(cfg,&error) || inputs.size()!=2) return 2;
    std::vector<dr::ReplayExportJob> frozen;
    QImage frame(cfg.size,QImage::Format_ARGB32);
    for (bool merge : {false,true,false,true}) {
        if (!engine.setMergeAudio(merge) || !engine.microphoneActive() || !engine.audioActive()) return 3;
        QElapsedTimer clock;
        clock.start();
        for (int i=0; i<260; ++i) {
            if (!(i%3)) {
                frame.fill(QColor::fromRgb(i%255,50,100));
                engine.submitFrame(frame);
            }
            for (auto* input : inputs) input->tick();
            const auto left = (i+1)*10-clock.elapsed();
            if (left>0) QThread::msleep(static_cast<unsigned long>(left));
        }
        dr::ReplayExportJob job;
        if (!engine.createSnapshotWithAudio(2.5,&job.packets,&job.streamInfo,&job.audioPackets,
            &job.audioInfo,&job.audioStartPts,&error,&job.micPackets)) {
            std::fprintf(stderr,"%s\n",qPrintable(error));
            return 4;
        }
        if (job.audioPackets.empty() || merge != job.micPackets.empty()) return 5;
        frozen.emplace_back(std::move(job));
    }
    if (inputs.size()!=2 || inputs[0]->starts!=1 || inputs[1]->starts!=1) return 6;
    engine.stop();
    int index=0;
    for (const auto& job : frozen) {
        const bool merge = job.micPackets.empty();
        for (int mode=0; mode<(merge ? 2 : 3); ++mode) {
            const bool systemOnly = mode==2;
            auto cut = mode==0 ? job : dr::selectFrozenReplay(job,1.35,
                systemOnly ? dr::ReplayAudioChoice::SystemOnly : dr::ReplayAudioChoice::Both);
            const auto path = tmp.filePath(QString::number(++index)+(mode ? ".mkv" : ".mp4"));
            if (!dr::exportSnapshot(cut.packets,cut.streamInfo,cut.audioPackets,cut.audioInfo,cut.audioStartPts,
                path,mode ? "matroska" : "mp4",&error,cut.micPackets)) return 7;
            const auto main = decode(path,0);
            const auto extra = decode(path,1);
            const double desktop = level(main,600), voice = level(main,1000), isolated = level(extra,1000);
            std::printf("merge=%d mode=%d desktop=%.4f mic=%.4f separate=%.4f\n",
                        int(merge),mode,desktop,voice,isolated);
            if (desktop<0.025 || voice<0 || (merge ? voice<0.05 : voice>0.001)) return 8;
            if (merge || systemOnly) {
                if (!extra.isEmpty()) return 9;
            } else if (isolated<0.05 || level(extra,600)>0.001) return 10;
        }
    }
    return 0;
}
}
