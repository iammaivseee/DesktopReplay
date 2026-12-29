#pragma once
#include "app/Sequence.hpp"
#include <QTemporaryDir>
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
    return 0;
}
}
