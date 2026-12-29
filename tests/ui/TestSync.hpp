#pragma once
#include <QMediaMetaData>
#include <array>

// Exercise the actual QML readers with muted synthetic media. Each switch must
// destroy the previous readers, even when the next file has the same layout.
static int testSync(QApplication& qt, dr::Application& app, QTemporaryDir& directory, QQuickWindow* window)
{
    auto pump = [&](int ms) {
        QElapsedTimer clock;
        clock.start();
        do {
            qt.processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QThread::msleep(5);
        } while (clock.elapsed() < ms);
    };
    auto wait = [&](auto ready) {
        QElapsedTimer clock;
        clock.start();
        while (!ready() && clock.elapsed() < 6000) pump(10);
        return ready();
    };
    for (int n : {1,2,8}) {
        QStringList args{"-v","error","-nostdin","-f","lavfi","-i","testsrc2=s=160x90:r=30:d=6",
                         "-f","lavfi","-i","sine=frequency=600:sample_rate=48000:duration=6","-map","0:v"};
        for (int i=0; i<n; ++i) args << "-map" << "1:a";
        args << "-c:v" << "libx264" << "-preset" << "ultrafast" << "-threads:v" << "2"
             << "-g" << "30" << "-c:a" << "aac" << directory.filePath(QString::number(n)+".mp4");
        CHECK_UI(QProcess::execute(qt.applicationDirPath()+"/ffmpeg.exe",args)==0);
    }
    app.dismissEditorGuide();
    CHECK_UI(window && window->setProperty("currentPage","Library"));
    pump(20);
    auto* gallery = window->findChild<QObject*>("galleryPage");
    auto* master = window->findChild<QMediaPlayer*>("clipPlayer");
    CHECK_UI(gallery && master && master->audioOutput());
    master->audioOutput()->setMuted(true);
    app.library()->refresh();
    auto* edit = qobject_cast<dr::Timeline*>(app.library()->editor());
    CHECK_UI(edit);
    QList<QPointer<QMediaPlayer>> readers;
    auto released = [&] {
        for (const auto& reader : readers) if (reader) return false;
        return true;
    };
    auto seek = [&](int ms) { return QMetaObject::invokeMethod(gallery,"seek",Q_ARG(QVariant,ms)); };
    for (int round=0; round<30; ++round) {
        const int tracks = std::array{1,2,8}[round%3];
        QVariant clip;
        for (const auto& item : app.library()->clips())
            if (item.toMap()["name"]==QString::number(tracks)+".mp4") clip=item;
        CHECK_UI(clip.isValid() && QMetaObject::invokeMethod(gallery,"choose",Q_ARG(QVariant,clip)));
        CHECK_UI(wait([&]{return released() && master->duration()>=5900 && master->audioTracks().size()==tracks;}));
        readers.clear();
        for (int i=1; i<tracks; ++i) {
            const auto idx = QString::number(i);
            auto* item = visualChild(window->contentItem(),"monitorReader"+idx,true);
            CHECK_UI(item);
            auto* aux = item->findChild<QMediaPlayer*>("monitorPlayer"+idx);
            CHECK_UI(aux && wait([&]{return item->property("ready").toBool();}));
            CHECK_UI(aux->activeAudioTrack()==i && aux->activeVideoTrack()==-1 && aux->audioOutput()->isMuted());
            readers.append(aux);
        }
        if (round>=3) continue;
        CHECK_UI(QMetaObject::invokeMethod(gallery,"startEditing"));
        CHECK_UI(edit->cut(-1,1800,2300));
        CHECK_UI(seek(300));
        master->play();
        CHECK_UI(wait([&]{return master->isPlaying();}));
        for (int i=0; i<20; ++i) {
            if (i==8) master->pause();
            if (i==10) master->play();
            CHECK_UI(seek(i==19 ? 1400 : (i*1171)%4000));
            pump(35);
            if (i==9) {
                for (auto reader : readers) CHECK_UI(reader && !reader->isPlaying() && qAbs(reader->position()-master->position())<=100);
            }
        }
        pump(1000);
        qint64 drift=0;
        for (auto reader : readers) {
            CHECK_UI(reader && reader->isPlaying());
            drift=qMax(drift,qAbs(reader->position()-master->position()));
        }
        std::fprintf(stderr,"sync tracks=%d master=%lld maxDriftMs=%lld\n",tracks,master->position(),drift);
        CHECK_UI(master->isPlaying() && master->position()>=2600 && master->position()<3400 && drift<=100);
        master->pause();
        if (tracks==8) {
            edit->audio(0,0,false);
            edit->audio(1,100,false);
            edit->audio(7,200,false);
            CHECK_UI(master->audioOutput()->volume()==0);
            CHECK_UI(qAbs(readers.first()->audioOutput()->volume()-0.3)<0.001);
            CHECK_UI(qAbs(readers.last()->audioOutput()->volume()-0.6)<0.001);
            QString output;
            const auto link=QObject::connect(edit,&dr::Timeline::rendered,[&](QUrl url,bool,QString){output=url.toLocalFile();});
            CHECK_UI(edit->render(false,false,false,-1) && wait([&]{return edit->progress()<0;}));
            QObject::disconnect(link);
            CHECK_UI(!output.isEmpty());
            const auto zero=fixture::level(fixture::decode(output,0),600);
            const auto unity=fixture::level(fixture::decode(output,1),600);
            const auto twice=fixture::level(fixture::decode(output,7),600);
            std::fprintf(stderr,"export levels %.5f %.5f %.5f\n",zero,unity,twice);
            CHECK_UI(zero>=0 && zero<0.001 && unity>0.1 && qAbs(twice/unity-2)<0.04);
        }
        CHECK_UI(QMetaObject::invokeMethod(gallery,"exitEditor"));
    }
    window->showMinimized();
    CHECK_UI(wait([&]{return released() && !window->findChild<QObject*>("clipPlayer");}));
    window->showNormal();
    pump(30);
    CHECK_UI(window->setProperty("currentPage","Video"));
    CHECK_UI(wait([&]{return !window->findChild<QObject*>("clipPlayer");}));
    std::fprintf(stderr,"30 switches: released all auxiliary players and master\n");
    return 0;
}
