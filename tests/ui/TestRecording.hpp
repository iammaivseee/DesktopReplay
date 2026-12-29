#pragma once
#include "audio/WasapiLoopback.hpp"
#include "replay/ReplayEngine.hpp"
#include "replay/ReplaySelection.hpp"
#include "TestAudio.hpp"
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <limits>
#include <future>
#include <QThread>

namespace fixture {
// Use the actual capture callbacks, mixer thread, AAC encoders and export paths.
// Only the two device endpoints and the video frames are synthetic.
struct ToneInput final : dr::AudioInput {
    bool start(const dr::AudioCaptureConfig& config, std::function<int64_t()> clock,
               dr::AudioDataCallback callback, QString*) override
    {
        ++starts;
        if (starts == 1) firstId = config.deviceId;
        if (starts == 1 && failStartup) return false;
        if (firstId != config.deviceId) return false;
        if (starts == 2 && failFirstRetry) {
            QThread::msleep(120); // A slow driver must not block the recorder.
            return false;
        }
        nextTimestamp = -1;
        now = std::move(clock);
        send = std::move(callback);
        for (int i=0; i<480; ++i)
            samples[i*2] = samples[i*2+1] = float(0.03*std::sin(6.28318530718*(config.microphone ? 1000 : config.processId == 202 ? 1400 : 600)*i/48000));
        return true;
    }
    // WASAPI timestamps a packet when the device captures it, not when
    // a delayed consumer finally reads it. Reset the clock on reconnect.
    int64_t nextTimestamp = -1;
    void tick() {
        const auto limit=now();
        if (nextTimestamp<0 || limit-nextTimestamp>200000000) nextTimestamp=limit;
        while (nextTimestamp<=limit) {
            send(samples,480,2,48000,nextTimestamp);
            nextTimestamp+=10000000;
        }
    }
    void stop() override { send = {}; }
    bool isRunning() const override { return bool(send); }
    QString deviceName() const override { return "Synthetic"; }
    bool failFirstRetry = false, failStartup = false;
    QString firstId;
    int starts = 0;
    float samples[960]{};
    dr::AudioDataCallback send;
    std::function<int64_t()> now;
};

// A long GOP and an unchanged image reproduce a save between keyframes.
inline int earlySave()
{
    QTemporaryDir tmp;
    if (!tmp.isValid()) return 1;
    std::vector<ToneInput*> inputs;
    dr::ReplayEngine engine([&]{
        auto input = std::make_unique<ToneInput>();
        inputs.push_back(input.get());
        return input;
    });
    dr::ReplayEngineConfig cfg;
    cfg.size = QSize(320,180);
    cfg.gopSeconds = 5;
    const bool idle = qEnvironmentVariableIsSet("DR_EARLY_SAVE_IDLE");
    cfg.preferredEncoder = qEnvironmentVariable("DR_EARLY_SAVE_ENCODER", "libx264");
    cfg.systemAudioEnabled = cfg.microphoneEnabled = true;
    cfg.mergeAudio = true;
    QString error;
    if (!engine.start(cfg,&error) || inputs.size()!=2) return 2;
    QImage frame(cfg.size,QImage::Format_ARGB32);
    frame.fill(Qt::blue);
    std::printf("encoder=%s idle=%d\n",qPrintable(engine.encoderName()),int(idle));
    if (engine.encoderName()!=cfg.preferredEncoder) return 12;
    QElapsedTimer clock;
    clock.start();
    dr::ReplayExportJob frozen;
    for (int i=0; i<270; ++i) {
        if (i==100 && !engine.setMergeAudio(false)) return 3;
        if (i==180) {
            if (!engine.createSnapshotWithAudio(5,&frozen.packets,&frozen.streamInfo,
                    &frozen.audioPackets,&frozen.audioInfo,&frozen.audioStartPts,&error,&frozen.micPackets)) {
                std::fprintf(stderr,"800 ms after switching: %s\n",qPrintable(error));
                return 4;
            }
            std::printf("800 ms after switching: %.3fs video, %zu system + %zu microphone packets\n",
                        dr::frozenReplayDuration(frozen),frozen.audioPackets.size(),frozen.micPackets.size());
            if (frozen.audioPackets.empty() || frozen.micPackets.empty() ||
                dr::frozenReplayDuration(frozen)>1.0) return 5;
            // Lose the mic after opening the duration menu. The frozen selection
            // must keep its own microphone data and endpoint.
            inputs[1]->stop();
            engine.pollAudioInputs();
        }
        if (!i || (!idle && !(i%3))) engine.submitFrame(frame);
        for (auto* input : inputs) if (input->isRunning()) input->tick();
        const auto left = (i+1)*10-clock.elapsed();
        if (left>0) QThread::msleep(static_cast<unsigned long>(left));
    }
    engine.stop();

    frozen.reservedBytes = 1024;
    auto job = dr::selectFrozenReplay(frozen,1,dr::ReplayAudioChoice::Both);
    if (job.reservedBytes!=1024) return 14;
    job.outputDirectory = tmp.path();
    job.fileNameBase = "Replay_test";
    job.extension = job.formatName = "mp4";
    QFile existing(tmp.filePath("Replay_test.mp4"));
    if (!existing.open(QIODevice::WriteOnly) || existing.write("original")!=8) return 6;
    existing.close();
    QStringList files;
    int failures = 0;
    std::promise<void> started, proceed;
    auto writing = started.get_future(), resume = proceed.get_future();
    QString competingFile;
    dr::ReplayExporter exporter;
    QObject::connect(&exporter,&dr::ReplayExporter::exportStarted,
        [&](quint64, const QString& file) {
            if (!competingFile.isEmpty()) return;
            competingFile = file;
            started.set_value();
            resume.wait_for(std::chrono::seconds(5));
        });
    QObject::connect(&exporter,&dr::ReplayExporter::exportFinished,
        [&](quint64, bool ok, const QString&, const QString& file, double, double) {
            if (ok) files.append(file);
            else ++failures;
        });
    if (!exporter.enqueue(job) || writing.wait_for(std::chrono::seconds(5))!=std::future_status::ready)
        return 7;
    // The worker has popped the job. Simulate a competing writer claiming
    // both names while this export is still in progress.
    if (exporter.pendingJobs()!=1) return 15;
    for (const auto& name : {competingFile, competingFile+".part"}) {
        QFile other(name);
        if (!other.open(QIODevice::WriteOnly | QIODevice::NewOnly) || other.write("other")!=5) return 16;
    }
    const auto held = exporter.pendingRingBytes(job);
    if (!exporter.enqueue(job)) return 7;
    if (exporter.pendingRingBytes(job) != held) return 19;
    job.reservedBytes = std::numeric_limits<quint64>::max();
    if (!exporter.enqueue(job)) return 8;
    proceed.set_value();
    exporter.shutdown();
    if (exporter.pendingJobs()!=0) return 17;
    for (const auto& name : {competingFile, competingFile+".part"}) {
        QFile other(name);
        if (!other.open(QIODevice::ReadOnly) || other.readAll()!="other") return 18;
    }
    if (files.size()!=2 || files[0]==files[1] || failures!=1 ||
        QDir(tmp.path()).entryList({"*.part"},QDir::Files).size()!=1 ||
        !QDir(tmp.path()).entryList({".dr-replay-*"},QDir::Dirs|QDir::Hidden).isEmpty()) return 9;
    if (!existing.open(QIODevice::ReadOnly) || existing.readAll()!="original") return 10;
    for (const auto& file : files) {
        QProcess video;
        video.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
            {"-v","error","-xerror","-nostdin","-i",file,"-map","0:v:0","-f","null","-"});
        if (!video.waitForFinished(10000) || video.exitCode()!=0) return 13;
        const auto sys = decode(file,0,150), mic = decode(file,1,150);
        if (level(sys,600)<0.025 || level(mic,1000)<0.025 ||
            level(sys,1000)>0.001 || level(mic,600)>0.001) return 11;
    }
    // Hold four overlapping snapshots at a time behind a slow worker.
    // Drain via shutdown and account for every accepted request.
    dr::ReplayExporter stress;
    int completed = 0, rejected = 0;
    QObject::connect(&stress, &dr::ReplayExporter::exportStarted,
        [](quint64, const QString&) { QThread::msleep(5); });
    QObject::connect(&stress, &dr::ReplayExporter::exportFinished,
        [&](quint64, bool ok, const QString&, const QString& file, double, double) {
            if (ok && QFileInfo(file).size() > 0) ++completed;
            else ++rejected;
        });
    job.reservedBytes = 1024;
    QElapsedTimer deadline;
    deadline.start();
    for (int i = 0; i < 100; ++i) {
        while (stress.pendingJobs() >= 4 && deadline.elapsed() < 30000) QThread::msleep(2);
        job.fileNameBase = QString("Overlap_%1").arg(i);
        if (!stress.enqueue(job)) return 20;
    }
    stress.shutdown();
    if (completed != 100 || rejected || stress.pendingJobs() ||
        QDir(tmp.path()).entryList({"Overlap_*.mp4"}, QDir::Files).size() != 100) return 21;
    return 0;
}

inline int recordingRecovery()
{
    QTemporaryDir tmp;
    if (!tmp.isValid()) return 1;
    for (int scenario : {0,1,2}) {
        const bool merge = scenario==0;
        const bool missing = scenario==2;
        std::vector<ToneInput*> inputs;
        dr::ReplayEngine engine([&]{
            auto input = std::make_unique<ToneInput>();
            input->failStartup = missing && !inputs.empty();
            inputs.push_back(input.get());
            return input;
        });
        dr::ReplayEngineConfig cfg;
        cfg.size = QSize(320,180);
        cfg.gopSeconds = 1;
        cfg.bufferSeconds = 20;
        cfg.preferredEncoder = "libx264";
        cfg.systemAudioEnabled = cfg.microphoneEnabled = true;
        cfg.microphoneDeviceId = "pinned-microphone";
        cfg.audioDeviceId = "pinned-output";
        cfg.mergeAudio = merge;
        cfg.microphoneVolume = 200;
        QString error;
        if (!engine.start(cfg,&error) || inputs.size() != 2) return 2;
        const int lost = merge || missing ? 1 : 0;
        inputs[lost]->failFirstRetry = true;
        QImage frame(cfg.size,QImage::Format_ARGB32);
        QElapsedTimer clock;
        clock.start();
        qint64 slowestUs = 0, recovered = 0;
        for (int i=0; i<1000; ++i) {
            if (i==100 && !missing) inputs[lost]->stop();
            if (!(i%50)) {
                QElapsedTimer poll;
                poll.start();
                engine.pollAudioInputs();
                slowestUs = std::max<qint64>(slowestUs,poll.nsecsElapsed()/1000);
            }
            if (!(i%3)) {
                frame.fill(QColor::fromRgb(i%255,50,100));
                engine.submitFrame(frame);
            }
            if (i==150 && engine.setMergeAudio(!merge)) return 3;
            if (engine.audioActive()) inputs[0]->tick();
            if (engine.microphoneActive()) inputs[1]->tick();
            if (i>100 && !recovered && engine.audioActive() && engine.microphoneActive())
                recovered = clock.elapsed();
            const auto left = (i+1)*10-clock.elapsed();
            if (left>0) QThread::msleep(static_cast<unsigned long>(left));
        }
        std::printf("merge=%d restored=%lldms longest poll=%lldus\n",int(merge),recovered,slowestUs);
        if (!recovered || recovered<(missing ? 6000 : 7000) || slowestUs>=100000 ||
            inputs[lost]->starts!=3 || inputs[1-lost]->starts!=1 || engine.encoderRestarts()) return 4;
        const auto path = tmp.filePath(merge ? "merged.mp4" : "separate.mp4");
        if (!engine.saveSnapshot(20,path,&error)) return 5;
        engine.stop();
        for (int ms : {400, 4000, 9000}) {
            const auto main = decode(path,0,ms);
            const auto mic = merge ? main : decode(path,1,ms);
            const double desktop = level(main,600), voice = level(mic,1000);
            std::printf("at=%dms system=%.4f mic=%.4f\n",ms,desktop,voice);
            if (desktop<0 || voice<0) return 6;
            if (ms==4000 && lost==0 ? desktop>0.001 : desktop<0.025) return 7;
            if ((ms==4000 || (missing && ms==400)) && lost==1 ? voice>0.001 : voice<0.05) return 8;
            if (!merge && (level(main,1000)>0.001 || level(mic,600)>0.001)) return 9;
        }
    }
    return 0;
}

inline int recordingModes(bool chat = false)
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
    if (chat) {
        cfg.audioPid = 101;
        cfg.chatPid = 202;
        cfg.chatVolume = 50;
    }
    QString error;
    if (!engine.start(cfg,&error) || inputs.size()!=(chat ? 3 : 2)) return 2;
    std::vector<dr::ReplayExportJob> frozen;
    QImage frame(cfg.size,QImage::Format_ARGB32);
    for (bool merge : {false,true,false,true}) {
        if (!engine.setMergeAudio(merge) || !engine.microphoneActive() || !engine.audioActive()) return 3;
        if (chat && !engine.chatActive()) return 20;
        QElapsedTimer clock;
        clock.start();
        for (int i=0; i<260; ++i) {
            if (!(i%3)) {
                frame.fill(QColor::fromRgb(i%255,50,100));
                engine.submitFrame(frame);
            }
            for (auto* input : inputs) input->tick();
            if (chat && (i == 110 || i == 200) && !engine.markMoment()) return 24;
            const auto left = (i+1)*10-clock.elapsed();
            if (left>0) QThread::msleep(static_cast<unsigned long>(left));
        }
        dr::ReplayExportJob job;
        if (!engine.createSnapshotWithAudio(2.5,&job.packets,&job.streamInfo,&job.audioPackets,
            &job.audioInfo,&job.audioStartPts,&error,&job.micPackets,&job.chatPackets)) {
            std::fprintf(stderr,"%s\n",qPrintable(error));
            return 4;
        }
        if (job.audioPackets.empty() || merge != job.micPackets.empty()) return 5;
        if (chat && merge != job.chatPackets.empty()) return 21;
        job.markers = engine.markersFor(job.packets);
        if (chat && job.markers.size() != 2) return 25;
        frozen.emplace_back(std::move(job));
    }
    if (inputs.size()!=(chat ? 3 : 2) || inputs[0]->starts!=1 || inputs[1]->starts!=1) return 6;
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
                path,mode ? "matroska" : "mp4",&error,cut.micPackets,cut.chatPackets,cut.markers)) return 7;
            if (chat) {
                QProcess probe;
                probe.start(QCoreApplication::applicationDirPath()+"/ffprobe.exe",
                    {"-v","error","-show_entries","format_tags=comment","-of","json",path});
                if (!probe.waitForFinished(5000) || cut.markers.empty()) return 26;
                QByteArray expected("DesktopReplay/1");
                for (int ms : cut.markers) expected += ',' + QByteArray::number(ms);
                if (!probe.readAllStandardOutput().contains(expected)) return 27;
            }
            const auto main = decode(path,0);
            const auto extra = decode(path,chat ? 2 : 1);
            if (chat) {
                const auto conversation = merge ? main : decode(path,1);
                const auto signal = level(conversation,1400);
                std::printf("chat=%.4f game=%.4f mic=%.4f\n",signal,level(conversation,600),level(conversation,1000));
                // Decode downmixes identical stereo channels to mono (+3 dB).
                const auto reference = level(main,600);
                if (reference < 0.025 || signal/reference < 0.44 || signal/reference > 0.56) return 22;
                if (!merge && (level(main,1400)>0.001 || level(extra,1400)>0.001 ||
                    level(conversation,600)>0.001 || level(conversation,1000)>0.001)) return 23;
            }
            const double desktop = level(main,600), voice = level(main,1000), isolated = level(extra,1000);
            std::printf("merge=%d mode=%d desktop=%.4f mic=%.4f separate=%.4f\n",
                        int(merge),mode,desktop,voice,isolated);
            if (desktop<0.025 || voice<0 || (merge ? voice<0.05 : voice>0.001)) return 8;
            if (merge || systemOnly) {
                if (!extra.isEmpty()) return 9;
            } else if (isolated<0.05 || level(extra,600)>0.001) return 10;
        }
    }
    if (!chat) {
        inputs.clear();
        cfg.systemAudioEnabled=false;
        if (!engine.start(cfg,&error) || inputs.size()!=1) return 28;
        QElapsedTimer clock;
        clock.start();
        for (int i=0;i<180;++i) {
            if (!(i%3)) engine.submitFrame(frame);
            inputs.front()->tick();
            const auto left=(i+1)*10-clock.elapsed();
            if (left>0) QThread::msleep(static_cast<unsigned long>(left));
        }
        dr::ReplayExportJob job;
        if (!engine.createSnapshotWithAudio(2,&job.packets,&job.streamInfo,&job.audioPackets,
            &job.audioInfo,&job.audioStartPts,&error,&job.micPackets)) return 29;
        engine.stop();
        if (!job.audioInfo.microphoneOnly || job.audioPackets.empty() || !job.micPackets.empty() ||
            !dr::selectFrozenReplay(job,1.5,dr::ReplayAudioChoice::SystemOnly).audioPackets.empty()) return 30;
        const auto cut=dr::selectFrozenReplay(job,1.5,dr::ReplayAudioChoice::Both);
        for (const auto& format : {QString("mp4"),QString("matroska")}) {
            const auto path=tmp.filePath(format=="mp4" ? "mic.mp4" : "mic.mkv");
            if (!dr::exportSnapshot(cut.packets,cut.streamInfo,cut.audioPackets,cut.audioInfo,cut.audioStartPts,
                path,format,&error) || level(decode(path,0),1000)<0.05) return 31;
            QProcess probe;
            probe.start(QCoreApplication::applicationDirPath()+"/ffprobe.exe",
                {"-v","error","-select_streams","a","-show_entries","stream_tags=title,handler_name",path});
            if (!probe.waitForFinished(5000) || !probe.readAllStandardOutput().contains("Microphone")) return 32;
        }
    }
    return 0;
}
}
