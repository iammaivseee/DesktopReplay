#pragma once
#include "app/Sequence.hpp"
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QElapsedTimer>
#include <QThread>
#include <QCryptographicHash>
#include "TestAudio.hpp"

namespace fixture {
inline int sequenceTest()
{
    QTemporaryDir tmp;
    if (!tmp.isValid()) return 1;
    auto run=[](const QString& name,QStringList args) {
        QProcess p;
        p.start(QCoreApplication::applicationDirPath()+"/"+name+".exe",args);
        return p.waitForFinished(30000) && p.exitCode()==0;
    };
    QStringList names{"A's video.mp4","Игра.mkv","Final.mp4"};
    QList<QByteArray> before;
    auto hash=[](QString file) {
        QFile f(file);
        QCryptographicHash sha(QCryptographicHash::Sha256);
        return f.open(QIODevice::ReadOnly) && sha.addData(&f) ? sha.result() : QByteArray();
    };
    for (int i=0;i<3;++i) {
        const auto src=tmp.filePath(names[i]);
        QStringList args{"-v","error","-nostdin","-f","lavfi","-i",
            QString("testsrc2=s=%1:r=%2:d=1").arg(i==1?"256x144":"320x180").arg(30+i*15)};
        if (i!=1) args << "-f" << "lavfi" << "-i" << "sine=f=600:r=48000:d=1";
        if (i==2) args << "-f" << "lavfi" << "-i" << "sine=f=1000:r=48000:d=1"
            << "-map" << "0:v" << "-map" << "1:a" << "-map" << "2:a" << "-metadata:s:a:1" << "handler_name=Microphone";
        args << "-c:v" << "libx264" << "-threads" << "2" << "-c:a" << "aac" << src;
        if (!run("ffmpeg",args)) return 2;
        before.append(hash(src));
    }
    dr::Sequence seq;
    seq.setRoot(tmp.path());
    auto waitFor=[](dr::Sequence& seq) {
        QElapsedTimer clock;
        clock.start();
        while (seq.progress()>=0 && clock.elapsed()<60000) {
            QCoreApplication::processEvents();
            QThread::msleep(3);
        }
        return seq.progress()<0;
    };
    QString saved;
    QObject::connect(&seq,&dr::Sequence::notice,[&](QString name,bool ok) {
        std::printf("sequence: %s (%d)\n",qPrintable(name),int(ok));
        saved=ok ? tmp.filePath(name) : QString();
    });
    auto render=[&] {
        saved.clear();
        return seq.render() && waitFor(seq) && !saved.isEmpty() &&
            run("ffmpeg",{"-v","error","-nostdin","-xerror","-i",saved,"-map","0","-f","null","-"});
    };
    if (!seq.append(names[0]) || !waitFor(seq) || !seq.copy() || !render()) return 3;
    if (!seq.split(0,500) || !seq.move(0,1) || !seq.remove(0)) return 4;
    seq.undo(); seq.undo(); seq.undo();
    if (seq.items().size()!=1 || !seq.copy()) return 5;
    for (int i=1;i<3;++i) if (!seq.append(names[i]) || !waitFor(seq)) return 6;
    if (seq.copy() || !seq.gain(2,1,150) || !seq.trim(0,50,950)) return 7;
    const auto project=tmp.filePath("Mix.drseq");
    if (!seq.save(project) || !seq.load(project) || seq.dirty() || !render()) return 8;
    const auto quiet=level(decode(saved,0,1200),600), game=level(decode(saved,0,300),600);
    const auto voice=level(decode(saved,1,2300),1000), blank=level(decode(saved,1,300),1000);
    std::printf("sequence ms=%d game=%.4f silence=%.4f mic=%.4f pad=%.4f\n",seq.duration(),game,quiet,voice,blank);
    if (quiet<0 || quiet>0.001 || game<0.08 || voice<0.15 || blank<0 || blank>0.001) return 9;
    const auto cancelOnStart=QObject::connect(&seq,&dr::Sequence::progressChanged,[&] {
        if (seq.progress()==0) seq.cancel();
    });
    if (seq.render() || seq.progress()!=-1) return 20;
    QObject::disconnect(cancelOnStart);
    const auto cancelOnVerify=QObject::connect(&seq,&dr::Sequence::progressChanged,[&] {
        if (seq.progress()==98) seq.cancel();
    });
    saved.clear();
    if (!seq.render() || !waitFor(seq) || !saved.isEmpty() ||
        !QDir(tmp.path()).entryList({".dr-sequence-*"},QDir::Dirs|QDir::Hidden).isEmpty()) return 21;
    QObject::disconnect(cancelOnVerify);
    if (!seq.render()) return 10;
    seq.cancel();
    if (seq.progress()!=-1) return 11;
    seq.setReserve(1ull<<60);
    if (seq.render()) return 12;
    seq.setReserve(0);
    for (int i=0;i<3;++i) if (hash(tmp.filePath(names[i]))!=before[i]) return 13;
    dr::Sequence many;
    many.setRoot(tmp.path());
    for (int i=0;i<20;++i) if (!many.append(names[0]) || !waitFor(many)) return 14;
    QString longFile;
    QObject::connect(&many,&dr::Sequence::notice,[&](QString name,bool ok) {
        if (ok) longFile=tmp.filePath(name);
    });
    if (!many.copy() || many.duration()!=20000 || !many.render()) return 15;
    QElapsedTimer clock;
    clock.start();
    while (many.progress()>=0 && clock.elapsed()<60000) { QCoreApplication::processEvents(); QThread::msleep(5); }
    if (QDir(tmp.path()).entryList({"Sequence_*.mkv"},QDir::Files).size()!=3) return 16;
    if (longFile.isEmpty() || !run("ffmpeg",{"-v","error","-nostdin","-xerror","-i",longFile,"-map","0","-f","null","-"})) return 17;
    if (!QFile::rename(tmp.filePath(names[0]),tmp.filePath("renamed.mp4")) || seq.render() ||
        !seq.relink(0,"renamed.mp4") || !seq.save(project)) return 18;
    seq.clearProject();
    if (seq.dirty() || !seq.items().isEmpty() || !seq.load(project)) return 19;
    QFile good(project);
    if (!good.open(QIODevice::ReadOnly)) return 22;
    const auto original=good.readAll();
    for (QByteArray value : {"null","-1","201","99.5","\"100\"","{}"}) {
        QByteArray corrupt=original;
        corrupt.replace("\"gains\":[100]", "\"gains\":["+value+"]");
        QFile bad(tmp.filePath("bad.drseq"));
        if (corrupt==original || !bad.open(QIODevice::WriteOnly) || bad.write(corrupt)!=corrupt.size()) return 23;
        bad.close();
        if (seq.load(bad.fileName()) || seq.items().size()!=3 || seq.dirty()) return 24;
    }

    // Alternate containers, resolutions, source cadence and channel roles.
    // The two series of tones reveal swapped clips, missing padding and drift.
    seq.clearProject();
    for (int i=0;i<20;++i) {
        const auto name=QString("part%1.").arg(i)+(i%2 ? "mp4" : "mkv");
        QStringList args{"-v","error","-nostdin","-f","lavfi","-i",
            QString("testsrc2=s=%1:r=%2:d=1").arg(i%2?"256x144":"320x180").arg(30+i%3*15),
            "-f","lavfi","-i",QString("sine=f=%1:r=48000:d=1").arg(400+i*40)};
        if (i%2) args << "-f" << "lavfi" << "-i" << "sine=f=1500:r=44100:d=1"
            << "-map" << "0:v" << "-map" << "1:a" << "-map" << "2:a" << "-metadata:s:a:1" << "handler_name=Microphone";
        if (i%3==2) args << "-vf" << "select='if(lt(t,0.5),not(mod(n,3)),1)'" << "-fps_mode:v" << "vfr";
        args << "-metadata" << "comment=DesktopReplay/1,400" << "-c:v" << "libx264" << "-threads" << "2" << "-c:a" << "aac" << tmp.filePath(name);
        if (!run("ffmpeg",args) || !seq.append(name,100,900) || !waitFor(seq) || seq.items().size()!=i+1) return 25;
    }
    if (seq.copy() || seq.duration()!=16000 || !render()) return 26;
    for (int track=0;track<2;++track) {
        QProcess decoder;
        decoder.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
            {"-v","error","-xerror","-nostdin","-i",saved,"-map",QString("0:a:%1").arg(track),
             "-ar","48000","-ac","1","-f","f32le","pipe:1"});
        if (!decoder.waitForFinished(15000) || decoder.exitCode()!=0) return 27;
        const auto audio=decoder.readAllStandardOutput();
        if (std::abs(audio.size()/192-16000)>80) return 28;
        for (int i=0;i<20;++i) for (int offset : {60,640}) {
            const double n=level(audio.mid((i*800+offset)*192,19200),track ? 1500 : 400+i*40);
            if (n<0 || (track && !(i%2) ? n>0.001 : n<0.08)) {
                std::printf("bad join %d +%d ms, track %d, amplitude %.4f\n",i,offset,track,n);
                return 29;
            }
        }
    }
    dr::Sequence check;
    check.setRoot(tmp.path());
    if (!check.append(QFileInfo(saved).fileName()) || !waitFor(check) || check.items().size()!=1) return 30;
    const auto marks=check.items().front().toMap()["markers"].toList();
    if (marks.size()!=20) return 31;
    for (int i=0;i<20;++i) if (marks.at(i).toInt()!=i*800+300) return 32;
    std::printf("20 mixed clips, 20 markers, 80 audio checks passed\n");
    return 0;
}
}
