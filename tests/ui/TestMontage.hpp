#pragma once
#include "app/Timeline.hpp"
#include "app/ReplayLibrary.hpp"
#include <QTemporaryDir>
#include <QCryptographicHash>
#include <QDir>
#include <QThread>
#include <QElapsedTimer>

namespace fixture {
inline int montage(bool stress)
{
    QTemporaryDir tmp;
    if (!tmp.isValid()) return 1;
    const auto src = tmp.filePath("original.mp4");
    auto run = [](QString exe, QStringList args) {
        QProcess tool;
        tool.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        tool.start(QCoreApplication::applicationDirPath()+"/"+exe+".exe", args);
        if (!tool.waitForFinished(120000) || tool.exitCode()) return QByteArray();
        return tool.readAllStandardOutput();
    };
    const QString size = stress ? "1920x1080:r=60" : "320x180:r=30";
    run("ffmpeg",{"-v","error","-nostdin","-f","lavfi","-i","testsrc2=s="+size+":d=24",
                  "-f","lavfi","-i","sine=frequency=600:sample_rate=48000:duration=24",
                  "-f","lavfi","-i","sine=frequency=1000:sample_rate=48000:duration=24",
                  "-map","0:v","-map","1:a","-map","2:a","-c:v","libx264","-preset","ultrafast",
                  "-threads:v","3","-g","60","-c:a","aac",src});
    if (QFileInfo(src).size() < 10240) return 2;
    if (!stress) {
        for (const QString ext : {".mp4",".mkv"}) {
            QTemporaryDir work;
            if (!work.isValid()) return 30;
            const auto before=work.filePath("Клип"+ext), after=work.filePath("Матч"+ext);
            const QString suffix=".desktopreplay.json";
            run("ffmpeg",{"-v","error","-nostdin","-i",src,"-map","0","-c","copy",before});
            auto hash=[](QString file) {
                QFile f(file);
                QCryptographicHash sha(QCryptographicHash::Sha256);
                return f.open(QIODevice::ReadOnly) && sha.addData(&f) ? sha.result() : QByteArray();
            };
            const auto original=hash(before);
            dr::ReplayLibrary library;
            library.setDirectory(work.path());
            library.refresh();
            dr::Timeline project;
            if (original.isEmpty() || !project.open(before,24000,2,0) || !project.cut(-1,500,2000)) return 31;
            project.audio(1,175,false);
            if (!project.fades(1000,1000) || !project.checkpoint() || !project.hasDraft()) return 50;
            const auto draft = project.state();
            project.close();
            if (!project.open(before,24000,2,0) || !project.restoreDraft() || project.state()!=draft) return 51;
            project.undo();
            if (project.dirty()) return 52;
            project.redo();
            const auto state=project.state();
            if (!project.save() || project.hasDraft()) return 32;
            project.close();
            if (!library.renameClip("Клип"+ext,"Матч")) return 33;
            if (!project.open(after,24000,2,0) || !project.load() || project.state()!=state
                || hash(after)!=original || QFileInfo::exists(before+suffix)) {
                std::fprintf(stderr,"Project did not follow renamed video %s\n",qPrintable(ext));
                return 34;
            }
            project.close();
            QFile collision(before+suffix);
            if (!collision.open(QIODevice::NewOnly|QIODevice::WriteOnly) || collision.write("foreign")!=7) return 35;
            collision.close();
            const auto prior=hash(before+suffix);
            if (library.renameClip("Матч"+ext,"Клип") || hash(before+suffix)!=prior
                || hash(after)!=original || !QFileInfo::exists(after+suffix)) return 36;
            if (!QFile::rename(after,before) || !project.open(before,24000,2,0)
                || project.relink(after+suffix) || project.save() || hash(before+suffix)!=prior) return 37;
            if (!collision.remove() || !project.relink(after+suffix) || !project.load()
                || project.state()!=state || !QFileInfo::exists(after+suffix)) return 38;
            std::printf("Rename, conflict, relink OK %s\n",qPrintable(ext));
        }
        const auto fingerprint = [&] {
            QFile f(src);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            return f.open(QIODevice::ReadOnly) && hash.addData(&f) ? hash.result() : QByteArray();
        };
        const auto sourceHash = fingerprint();
        const auto clean = [&] {
            const QDir folder(tmp.path());
            return folder.entryList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden)==QStringList{"original.mp4"}
                && !sourceHash.isEmpty() && sourceHash==fingerprint();
        };
        qint64 free = 0;
        dr::Timeline test([&](const QString&) { return free; });
        if (!test.open(src,24000,2,1024)) return 20;
        QString error, published;
        QObject::connect(&test,&dr::Timeline::rendered,[&](QUrl url,bool,QString reason) {
            published = url.toLocalFile();
            error = reason;
        });
        if (test.render(false,false,false,-1) || error.isEmpty() || !clean()) return 21;
        const auto noSpace = error;
        for (const bool preview : {false,true}) {
            error.clear();
            free = 1024*1024*1024;
            if (!test.render(preview,false,false,-1)) return 22;
            // Keep the real file system intact while simulating a competing write.
            free = 512;
            QElapsedTimer wait;
            wait.start();
            while (test.progress()>=0 && wait.elapsed()<10000) {
                QCoreApplication::processEvents();
                QThread::msleep(5);
            }
            if (test.progress()>=0 || !published.isEmpty() || error!=noSpace || !clean()) return 23;
        }
        free = 1024*1024*1024;
        if (!test.cut(-1,5000,10000) || !test.render(false,false,false,-1)) return 24;
        QElapsedTimer wait;
        wait.start();
        bool staged = false;
        while (test.progress()>=0 && wait.elapsed()<5000) {
            QCoreApplication::processEvents();
            const auto paths = QDir(tmp.path()).entryList({".dr-edit-*"},QDir::Dirs|QDir::Hidden);
            if (!paths.isEmpty() && QFileInfo::exists(tmp.filePath(paths.first()+"/render.part"))) {
                staged = true;
                break;
            }
            QThread::msleep(2);
        }
        test.cancel();
        if (!staged || test.progress()>=0 || !clean() || !published.isEmpty()) return 25;
        std::puts("Reserve before/during render, preview and live cancellation: source SHA-256 unchanged, no leftovers");
    }
    if (!stress) {
        dr::Timeline accurate;
        if (!accurate.open(src,24000,2,0) || !accurate.keepRange(1351,4971)
            || accurate.length()!=3620 || !accurate.fades(1000,1000)) return 54;
        QString file;
        QObject::connect(&accurate,&dr::Timeline::rendered,[&](QUrl url,bool,QString) { file = url.toLocalFile(); });
        if (!accurate.render(false,false,false,-1)) return 55;
        QElapsedTimer clock;
        clock.start();
        while (accurate.progress()>=0 && clock.elapsed()<10000) {
            QCoreApplication::processEvents();
            QThread::msleep(5);
        }
        if (file.isEmpty()) return 56;
        const auto duration = run("ffprobe",{"-v","error","-show_entries","format=duration","-of","csv=p=0",file}).trimmed().toDouble();
        const auto head = level(decode(file,0,50),600), mid = level(decode(file,0,1650),600);
        const auto tail = level(decode(file,0,3300),600);
        std::printf("exact=%.4f fade=%.5f/%.5f/%.5f\n",duration,head,mid,tail);
        if (qAbs(duration-3.620)>0.034 || mid<0.08 || head<0 || tail<0 || head>mid*0.25 || tail>mid*0.4) return 57;
    }
    dr::Timeline edit;
    if (!edit.open(src,24000,2,0) || !edit.cut(1,5000,8000) || !edit.cut(-1,15000,20000)
        || !edit.cut(-2,9000,10000) || edit.length()!=19000) return 3;
    QString out;
    QObject::connect(&edit,&dr::Timeline::rendered,[&](QUrl url,bool,QString error) {
        out = url.toLocalFile();
        if (!error.isEmpty()) std::fprintf(stderr,"%s\n",qPrintable(error));
    });
    QElapsedTimer clock;
    clock.start();
    std::puts("rendering");
    std::fflush(stdout);
    if (!edit.render(false,false,false,-1)) return 4;
    int peakProgress = 0;
    while (edit.progress()>=0 && clock.elapsed()<120000) {
        peakProgress = qMax(peakProgress,edit.progress());
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    std::printf("render ms=%lld, peak progress=%d\n",clock.elapsed(),peakProgress);
    if (out.isEmpty() || (stress && peakProgress<1)) return 5;
    const auto lengths = run("ffprobe",{"-v","error","-show_entries","stream=duration","-of","csv=p=0",out}).trimmed().split('\n');
    if (lengths.size()!=3) return 6;
    for (const auto& len : lengths) {
        std::printf("duration=%.6f\n",len.trimmed().toDouble());
        if (qAbs(len.trimmed().toDouble()-19.)>0.034) return 7;
    }
    // Decode each complete track once. A short seek near EOF can yield an
    // incomplete pipe read, and isolated samples alone miss a truncated tail.
    auto pcm = [&](int index) {
        return run("ffmpeg",{"-v","error","-xerror","-nostdin","-i",out,
                             "-map",QString("0:a:%1").arg(index),"-ar","48000","-ac","1","-f","f32le","pipe:1"});
    };
    const auto systemPcm=pcm(0), micPcm=pcm(1);
    constexpr int bytesPerMs = 48 * sizeof(float);
    for (const auto* track : {&systemPcm,&micPcm}) {
        std::printf("decoded samples=%lld\n",static_cast<long long>(track->size()/sizeof(float)));
        // AAC padding may contribute up to one additional 1024-sample block.
        if (qAbs(track->size()-19000*bytesPerMs)>1024*int(sizeof(float))) return 8;
    }
    for (int ms : {4750,5100,7700,8050,14800,15000,18500,18850}) {
        const auto system=level(systemPcm.mid(ms*bytesPerMs,100*bytesPerMs),600);
        const auto mic=level(micPcm.mid(ms*bytesPerMs,100*bytesPerMs),1000);
        std::printf("ms=%d system=%.4f mic=%.4f\n",ms,system,mic);
        const bool quiet = ms>=5000 && ms<8000;
        if (system<0.10 || mic<0 || (quiet ? mic>0.001 : mic<0.10)) return 8;
    }
    for (auto ts : {"8.5","9.5","10.5"}) {
        const auto frame = run("ffmpeg",{"-v","error","-nostdin","-ss",ts,"-i",out,"-frames:v","1","-vf","scale=1:1,format=gray","-f","rawvideo","pipe:1"});
        if (frame.size()!=1 || ((quint8(frame[0])<8) != (QString(ts)=="9.5"))) return 9;
    }
    if (!edit.save() || edit.dirty()) return 10;
    edit.close();
    if (!edit.open(src,24000,2,0) || !edit.load() || edit.length()!=19000) return 11;
    QFile project(src+".desktopreplay.json");
    if (!project.open(QIODevice::WriteOnly) || project.write("{}")!=2) return 12;
    project.close();
    if (edit.load() || edit.length()!=19000) return 13;
    return 0;
}
}
