#include "app/Application.hpp"
#include "app/UpdateChecker.hpp"
#include "../UpdateFixture.hpp"
#include "diagnostics/Logger.hpp"
#include <QApplication>
#include <QClipboard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTranslator>
#include <QFontDatabase>
#include <QEventLoop>
#include <QDir>
#include <QThread>
#include <QProcess>
#include <QMediaPlayer>
#include <QVideoSink>
#include <QPointer>
#include <QVideoFrame>
#include <QAudioOutput>
#include <QMouseEvent>
#include <QWheelEvent>
#ifdef Q_OS_WIN
#include "app/RecorderInstance.hpp"
#endif
#include <QElapsedTimer>
#ifdef DR_HAS_ENCODING
#include "replay/SnapshotExporter.hpp"
#include "TestAudio.hpp"
#include "TestMontage.hpp"
#include "TestRecording.hpp"
#include "TestSequence.hpp"
#endif
#include <cstdio>

#define CHECK_UI(expr) do { if (!(expr)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

static QQuickItem* visualChild(QQuickItem* parent, const QString& name, bool hidden = false)
{
    if (!parent || (!hidden && !parent->isVisible())) return nullptr;
    if (parent->objectName() == name) return parent;
    for (auto* item : parent->childItems())
        if (auto* match = visualChild(item, name, hidden)) return match;
    return nullptr;
}

#ifdef DR_HAS_ENCODING
#include "TestSync.hpp"

struct MeterInput final : dr::AudioInput {
    std::atomic<bool> running{false};
    dr::AudioDataCallback send;
    bool start(const dr::AudioCaptureConfig& config, std::function<int64_t()>,
               dr::AudioDataCallback callback, QString*) override
    {
        if (!config.microphone || config.processId || config.synthesizeSilence) return false;
        send = std::move(callback);
        running = true;
        return true;
    }
    void tick() {
        const float samples[]{-0.2f,0.1f};
        send(samples,1,2,48000,0);
    }
    void stop() override { running = false; }
    bool isRunning() const override { return running; }
    QString deviceName() const override { return "private-microphone"; }
};

struct TestApplication final : dr::Application {
    using Application::Application;
    mutable MeterInput* meter = nullptr;
    std::unique_ptr<dr::AudioInput> createProbeInput() const override
    {
        auto input = std::make_unique<MeterInput>();
        meter = input.get();
        return input;
    }
};
#endif

int main(int argc, char** argv)
{
    QApplication qt(argc, argv);
    if (qt.arguments().contains("--gallery-bench")) {
        QTemporaryDir tmp, empty;
        CHECK_UI(tmp.isValid() && empty.isValid());
        int created = 0;
        for (int count : {1000, 10000}) {
            for (; created < count; ++created) {
                QFile f(tmp.filePath(QString("Test_%1.mp4").arg(created, 5, 10, QChar('0'))));
                CHECK_UI(f.open(QIODevice::NewOnly | QIODevice::WriteOnly) && f.write("a") == 1);
            }
            dr::ReplayLibrary gallery;
            gallery.setDirectory(tmp.path());
            QElapsedTimer clock;
            clock.start();
            gallery.refresh();
            const auto response = clock.elapsed();
            while (gallery.clips().isEmpty() && clock.elapsed() < 5000) {
                qt.processEvents();
                QThread::msleep(1);
            }
            const auto first = clock.elapsed();
            while (gallery.clips().size() < count && clock.elapsed() < 20000) {
                qt.processEvents();
                QThread::msleep(2);
            }
            CHECK_UI(gallery.clips().size() == count);
            const auto full = clock.restart();
            const auto found = gallery.search("00999", false, 100).size();
            CHECK_UI(found == 1);
            std::printf("gallery=%d return=%lld first=%lld full=%lld search=%lld ms\n",
                        count, response, first, full, clock.elapsed());
            gallery.refresh();
            gallery.setDirectory(empty.path());
            gallery.refresh();
            qt.processEvents();
            CHECK_UI(gallery.clips().isEmpty());
        }
        return 0;
    }

#ifdef DR_HAS_ENCODING
    if (qt.arguments().contains("--sequence")) return fixture::sequenceTest();
    if (qt.arguments().contains("--early-save")) return fixture::earlySave();
    if (qt.arguments().contains("--audio-recovery")) return fixture::recordingRecovery();
    if (qt.arguments().contains("--chat-modes")) return fixture::recordingModes(true);
    if (qt.arguments().contains("--audio-modes")) return fixture::recordingModes();
    if (qt.arguments().contains("--bench-audio")) return fixture::benchmarkMixer();
    if (qt.arguments().contains("--montage")) return fixture::montage(qt.arguments().contains("--stress"));
#endif
#ifdef Q_OS_WIN
    {
        const auto key = QString("Local\\DesktopReplay.Test.%1").arg(qt.applicationPid()).toStdWString();
        dr::RecorderInstance first(key.c_str()), second(key.c_str());
        CHECK_UI(first.owner() && !second.owner());
        bool activated = false;
        first.listen(&qt,[&]{activated=true;});
        CHECK_UI(second.activate());
        QElapsedTimer clock;
        clock.start();
        while (!activated && clock.elapsed()<2000) qt.processEvents();
        CHECK_UI(activated);
    }
#endif
    QQuickStyle::setStyle("Basic");
    const auto previews = qEnvironmentVariable("DR_UI_PREVIEWS");
    QTranslator translator;
    if (!previews.isEmpty()) {
        const QString fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
        for (auto file : {"segoeui.ttf", "seguisb.ttf", "segoeuib.ttf"})
            QFontDatabase::addApplicationFont(fonts + file);
        qt.setFont(QFont("Segoe UI", 10));
        if (translator.load(qt.applicationDirPath() + "/desktopreplay_ru.qm"))
            qt.installTranslator(&translator);
    }
    QTemporaryDir directory;
    CHECK_UI(directory.isValid());
    CHECK_UI(dr::logging::initialize(directory.path()));
    const auto path = directory.filePath("settings.json");
    dr::SettingsManager settings(path);
    dr::AppSettings initial;
    initial.general.autoEnableReplayBuffer = false;
    if (qEnvironmentVariableIsSet("DR_TEST_GAME_WINDOW"))
        initial.hotkeys = {"Ctrl+Alt+Shift+F23", "Ctrl+Alt+Shift+F24"};
    initial.video.nativeResolution = true;
    initial.storage.outputDirectory = directory.path();
    settings.setSettings(initial);
    CHECK_UI(settings.save());

    // Load the controller without initialize(), which starts system services.
#ifdef DR_HAS_ENCODING
    TestApplication app(settings);
#else
    dr::Application app(settings);
#endif
    if (app.videoMonitorIds().isEmpty()) return 77;
    updateFixture::Network network;
    dr::UpdateChecker updater(network, QStringLiteral(DR_APP_VERSION));
    QQmlApplicationEngine engine;
    auto* context = engine.rootContext();
    context->setContextProperty("app", &app);
    context->setContextProperty("themeManager", app.themeManager());
    context->setContextProperty("updater", &updater);
    context->setContextProperty("trayAvailable", false);
    context->setContextProperty("startInBackground", false);
    engine.load(QUrl("qrc:/Main.qml"));
    CHECK_UI(!engine.rootObjects().isEmpty());
    auto* window = engine.rootObjects().first();
#ifdef DR_HAS_ENCODING
    if (qt.arguments().contains("--sync"))
        return testSync(qt, app, directory, qobject_cast<QQuickWindow*>(window));
#endif
    auto preview = [&](const QString& name) {
        if (previews.isEmpty()) return true;
        auto* view = qobject_cast<QQuickWindow*>(window);
        qt.processEvents();
        return view && view->grabWindow().save(QDir(previews).filePath(name + ".png"));
    };
    auto* status = window->findChild<QQuickItem*>("recordingStatus");
    auto* notice = window->findChild<QObject*>("saveNotification");
    CHECK_UI(status && notice && app.audioWarning().isEmpty());
    const auto warning = QCoreApplication::translate("dr::Application",
        "Microphone unavailable. Check Audio settings.");
    CHECK_UI(status->setProperty("warning",warning));
    qt.processEvents();
    CHECK_UI(status->property("text").toString()==warning && notice->property("visible").toBool());
    CHECK_UI(notice->property("message").toString()==warning);
    auto* shell = qobject_cast<QQuickWindow*>(window);
    CHECK_UI(shell);
    const auto hit = status->mapToScene(QPointF(status->width()/2,status->height()/2));
    for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent clickStatus(type,hit,hit,shell->mapToGlobal(hit.toPoint()),Qt::LeftButton,
            type==QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(shell,&clickStatus);
    }
    qt.processEvents();
    CHECK_UI(window->property("currentPage").toString()=="Audio/System");
    CHECK_UI(preview("audio-warning"));
    CHECK_UI(!app.testMicrophone(-1) && !app.testMicrophone(999));
#ifdef DR_HAS_ENCODING
    auto untilMeter = [&](auto ready) {
        QElapsedTimer clock;
        clock.start();
        while (!ready() && clock.elapsed()<2500) { qt.processEvents(); QThread::msleep(5); }
        return ready();
    };
    {
        auto source = std::make_unique<MeterInput>();
        auto* raw = source.get();
        std::atomic<bool> open = false;
        dr::MicrophoneProbe gated(std::move(source),"synthetic",200,[&]{return open.load();});
        CHECK_UI(untilMeter([&]{return gated.state()==dr::MicrophoneProbe::Listening;}));
        raw->tick();
        CHECK_UI(gated.takePeak()==0);
        open=true;
        raw->tick();
        CHECK_UI(qAbs(gated.takePeak()-0.4)<0.001 && gated.takePeak()==0);
        gated.cancel();
        CHECK_UI(untilMeter([&]{return gated.state()==dr::MicrophoneProbe::Closed;}));
    }
    auto* testButton = window->findChild<QObject*>("testMicrophone");
    auto* meterBar = window->findChild<QObject*>("microphoneMeter");
    CHECK_UI(testButton && meterBar && app.micTestAvailable());
    CHECK_UI(QMetaObject::invokeMethod(testButton,"clicked"));
    CHECK_UI(untilMeter([&]{return app.micTestState()=="probe";}) && !app.testMicrophone(0));
    for (int gain : {100,200,0}) {
        CHECK_UI(app.setRecordingGain(gain,false));
        app.meter->tick();
        CHECK_UI(untilMeter([&]{return qAbs(app.microphoneLevel()-0.002*gain)<0.001;}));
        CHECK_UI(qAbs(meterBar->property("value").toDouble()-app.microphoneLevel())<0.001);
        CHECK_UI(!app.replayActive() && app.microphoneVolume()==initial.audio.microphoneVolume);
        if (gain==200 && !previews.isEmpty()) {
            auto* audioPage = window->findChild<QObject*>("audioScroll");
            CHECK_UI(audioPage);
            auto* pane = audioPage->property("contentItem").value<QObject*>();
            CHECK_UI(pane);
            pane->setProperty("contentY",pane->property("contentHeight").toDouble()-pane->property("height").toDouble());
            CHECK_UI(preview("microphone-test"));
            pane->setProperty("contentY",0);
        }
    }
    app.meter->running=false;
    CHECK_UI(untilMeter([&]{return app.micTestState()=="failed";}));
    CHECK_UI(app.testMicrophone(0));
    app.endMicrophoneTest(); // cancel during startup
    CHECK_UI(untilMeter([&]{return app.micTestState().isEmpty();}));
    CHECK_UI(app.testMicrophone(0));
    app.sessionLocked(true);
    CHECK_UI(untilMeter([&]{return app.micTestState().isEmpty();}) && !app.testMicrophone(0));
    app.sessionLocked(false);
    CHECK_UI(app.testMicrophone(0));
    CHECK_UI(untilMeter([&]{return app.micTestState()=="probe";}));
#endif
    CHECK_UI(window->setProperty("currentPage","Overview"));
#ifdef DR_HAS_ENCODING
    CHECK_UI(untilMeter([&]{return app.micTestState().isEmpty();}));
#endif
    notice->setProperty("visible", false);
    CHECK_UI(status->setProperty("warning",warning));
    qt.processEvents();
    CHECK_UI(!notice->property("visible").toBool());
    CHECK_UI(status->setProperty("warning",QString()));
    CHECK_UI(status->setProperty("warning",warning));
    CHECK_UI(notice->property("visible").toBool());
    CHECK_UI(status->setProperty("warning",QString()));
    CHECK_UI(!notice->property("visible").toBool());
    auto* progressBar = window->findChild<QObject*>("downloadBar");
    auto* fill = window->findChild<QQuickItem*>("downloadFill");
    CHECK_UI(progressBar && fill);
    auto* updateDialog = window->findChild<QObject*>("updateDialog");
    auto* hideUpdate = window->findChild<QObject*>("hideUpdate");
    CHECK_UI(updateDialog && hideUpdate);
    CHECK_UI(QMetaObject::invokeMethod(window,"showUpdates"));
    network.last->send(updateFixture::release("99.0.0",updateFixture::hash()));
    network.last->finish();
    updater.download();
    network.last->send("te");
    qt.processEvents();
    CHECK_UI(updateDialog->property("percent").toInt()==50);
    CHECK_UI(QMetaObject::invokeMethod(hideUpdate,"clicked"));
    qt.processEvents();
    CHECK_UI(!updateDialog->property("visible").toBool() && updater.state()=="downloading");
    network.last->send("st");
    network.last->finish();
    qt.processEvents();
    CHECK_UI(updater.state()=="ready" && !updater.installBlocked());
    progressBar->setProperty("indeterminate", false);
    progressBar->setProperty("width", 300);
    for (const auto& theme : {"light", "dark"}) {
        app.themeManager()->setMode(theme);
        for (double value : {0.0, 0.66, 1.0}) {
            progressBar->setProperty("value", value);
            qt.processEvents();
            CHECK_UI(fill->parentItem()->width() > 0);
            CHECK_UI(qAbs(fill->width() - fill->parentItem()->width() * value) < 0.1);
            CHECK_UI(fill->property("color").value<QColor>() != app.themeManager()->colors()["elevatedSurface"].value<QColor>());
        }
    }
    CHECK_UI(!app.setRecordingDirectory("relative"));
    CHECK_UI(!app.setRecordingDirectory(path));
    CHECK_UI(!app.setReserveMiB(-1));
    CHECK_UI(app.setReserveMiB(256));
    CHECK_UI(settings.load() && settings.settings().storage.minFreeSpaceMiB == 256);
    QTemporaryDir destinations;
    CHECK_UI(app.setRecordingDirectory(destinations.path()));
    CHECK_UI(settings.load() && settings.settings().storage.outputDirectory == QDir(destinations.path()).canonicalPath());
    CHECK_UI(app.setRecordingDirectory(directory.path()));
    CHECK_UI(window->setProperty("currentPage", "Library"));
    qt.processEvents();
    auto* gallery = window->findChild<QObject*>("galleryPage");
    CHECK_UI(gallery && window->findChild<QObject*>("clipPlayer"));
    CHECK_UI(app.library()->clips().isEmpty());
    CHECK_UI(preview("library"));
    auto* lib = app.library();
    CHECK_UI(!lib->trashClip("../settings.json"));
    CHECK_UI(!lib->renameClip("settings.json", "oops"));
#ifdef DR_HAS_ENCODING
    {
        dr::ReplayBuffer video;
        dr::VideoEncoderConfig cfg;
        cfg.size = QSize(320, 180);
        cfg.preferredEncoder = "libx264";
        cfg.onPacket = [&](const AVPacket& p) { video.push(p, 0, 1); };
        QString error;
        auto encoder = dr::VideoEncoder::create(cfg, &error);
        CHECK_UI(encoder);
        std::vector<uint8_t> pixels(320 * 180 * 4);
        for (int i = 0; i < 90; ++i) {
            for (int y = 0; y < 180; ++y) {
                for (int x = 0; x < 320; ++x) {
                    const int j = (y * 320 + x) * 4;
                    pixels[j] = 100 + x / 3;
                    pixels[j+1] = 60 + (y + i) % 160;
                    pixels[j+2] = 16 + (x + 2*i) % 100;
                    pixels[j+3] = 255;
                }
            }
            if (i < 9) std::fill(pixels.begin(), pixels.end(), 0);
            CHECK_UI(encoder->encodeFrame(pixels.data(), 320 * 4, i, &error));
        }
        const auto info = encoder->streamInfo();
        CHECK_UI(encoder->finish(&error));
        const auto src = directory.filePath("Replay_2026-12-28_12-30-00_3s.mp4");
        const auto packets = video.snapshotLastSeconds(3);
        CHECK_UI(fixture::movie(src, packets, info, true, 100));
        const auto system = fixture::decode(src, 0), mic = fixture::decode(src, 1);
        CHECK_UI(fixture::level(system, 600) > 0.03 && fixture::level(system, 1000) < 0.001);
        CHECK_UI(fixture::level(mic, 1000) > 0.02 && fixture::level(mic, 600) < 0.001);
        const auto mergedFile = destinations.filePath("merged.mkv");
        CHECK_UI(fixture::movie(mergedFile, packets, info, false, 100));
        const auto mix = fixture::decode(mergedFile, 0);
        CHECK_UI(fixture::level(mix, 600) > 0.03 && fixture::level(mix, 1000) > 0.02);
        CHECK_UI(fixture::decode(mergedFile, 1).isEmpty());
        auto* gain = window->findChild<QObject*>("recordingMicVolume");
        CHECK_UI(gain && gain->setProperty("value",200.));
        CHECK_UI(QMetaObject::invokeMethod(gain,"moved"));
        qt.processEvents();
        const auto boostedFile = destinations.filePath("boosted.mp4");
        CHECK_UI(fixture::movie(boostedFile,packets,info,true,app.microphoneVolume()));
        const auto boosted = fixture::level(fixture::decode(boostedFile,1),1000);
        const auto ratio = boosted/fixture::level(mic,1000);
        std::fprintf(stderr,"Mic slider=%.0f effective=%d gain ratio=%.4f (%.3f dB)\n",
            gain->property("value").toDouble(),app.microphoneVolume(),ratio,20.*std::log10(ratio));
        CHECK_UI(ratio>1.95 && ratio<2.05);
        CHECK_UI(settings.load() && settings.settings().audio.microphoneVolume==200);
        CHECK_UI(qAbs(fixture::level(fixture::decode(boostedFile,0),600)-fixture::level(system,600))<0.0005);
        const auto boostedMix = destinations.filePath("boosted.mkv");
        CHECK_UI(fixture::movie(boostedMix,packets,info,false,app.microphoneVolume()));
        auto summed = fixture::decode(boostedMix,0);
        CHECK_UI(qAbs(fixture::level(summed,600)-fixture::level(mix,600))<0.001);
        CHECK_UI(qAbs(fixture::level(summed,1000)/fixture::level(mix,1000)-2)<0.05);
        CHECK_UI(gain->setProperty("value",0.) && QMetaObject::invokeMethod(gain,"moved"));
        const auto zeroFile = destinations.filePath("zero.mp4");
        CHECK_UI(fixture::movie(zeroFile,packets,info,true,app.microphoneVolume()));
        auto zeroVoice = fixture::level(fixture::decode(zeroFile,1),1000);
        CHECK_UI(zeroVoice>=0 && zeroVoice<0.0001 && fixture::level(fixture::decode(zeroFile,0),600)>0.03);
        CHECK_UI(gain->setProperty("value",100.) && QMetaObject::invokeMethod(gain,"moved"));
        CHECK_UI(app.microphoneVolume()==100);
        auto* sound = window->findChild<QObject*>("playerSound");
        CHECK_UI(sound && sound->setProperty("muted", true));
        CHECK_UI(QFile::copy(src, directory.filePath("other.mp4")));
        CHECK_UI(QFile::copy(src, directory.filePath("hidden.mp4.part")));
        lib->refresh();
        CHECK_UI(lib->clips().size() == 2);
        CHECK_UI(!lib->renameClip("other.mp4", "../invalid"));
        CHECK_UI(!lib->renameClip("other.mp4", "NUL"));
        CHECK_UI(!lib->renameClip("other.mp4", "Replay_2026-12-28_12-30-00_3s"));
        CHECK_UI(lib->renameClip("other.mp4", "Тест"));
        CHECK_UI(QFileInfo::exists(directory.filePath("Тест.mp4")));
        CHECK_UI(!lib->trim("Тест.mp4", 1000, 0));
        CHECK_UI(QMetaObject::invokeMethod(gallery, "choose", Q_ARG(QVariant, lib->clips().last())));
        CHECK_UI(QMetaObject::invokeMethod(gallery, "choose", Q_ARG(QVariant, lib->clips().first())));
        auto* player = window->findChild<QObject*>("clipPlayer");
        auto waitUntil = [&](auto ready) {
            QElapsedTimer timer;
            timer.start();
            while (!ready() && timer.elapsed() < 12000) {
                qt.processEvents();
                QThread::msleep(10);
            }
            return ready();
        };
        CHECK_UI(waitUntil([&]{ return player->property("duration").toInt() > 2700; }));
        CHECK_UI(!player->property("playing").toBool());
        CHECK_UI(waitUntil([&]{ return !gallery->property("loadingCover").toBool(); }));
        const auto cover = gallery->property("cover").toString().section(',', 1).toLatin1();
        const auto frame = QImage::fromData(QByteArray::fromBase64(cover));
        CHECK_UI(!frame.isNull() && frame.pixelColor(frame.width()/2, frame.height()/2).blue() > 70);
        CHECK_UI(!player->property("playing").toBool() && player->property("position").toInt() == 0);
        CHECK_UI(preview("initial-frame"));
        // Test a second library so opening the clips cannot disturb player state.
        dr::ReplayLibrary posters;
        for (auto color : {"black","blue"}) {
            const QString name = QString(color) + ".mkv";
            QProcess shortClip;
            shortClip.start(qt.applicationDirPath()+"/ffmpeg.exe",
                {"-nostdin","-v","error","-f","lavfi","-i",QString("color=c=%1:s=160x90:r=30:d=0.2").arg(color),
                 "-threads","1","-c:v","libx264",destinations.filePath(name)});
            CHECK_UI(shortClip.waitForFinished(6000) && !shortClip.exitCode());
            posters.setDirectory(destinations.path());
            posters.refresh();
            bool ready = false;
            QImage poster;
            auto connection = QObject::connect(&posters,&dr::ReplayLibrary::posterReady,[&](QString file,QString url) {
                if (file != name) return;
                ready = true;
                poster = QImage::fromData(QByteArray::fromBase64(url.section(',',1).toLatin1()));
            });
            posters.poster(name);
            CHECK_UI(waitUntil([&]{return ready;}) && !poster.isNull());
            CHECK_UI((poster.pixelColor(10,10).blue()>150) == (QString(color)=="blue"));
            QObject::disconnect(connection);
        }
        CHECK_UI(window->findChild<QObject*>("playClip"));
        CHECK_UI(QMetaObject::invokeMethod(gallery, "step", Q_ARG(QVariant, true)));
        CHECK_UI(waitUntil([&]{ return player->property("position").toInt() >= 30; }));
        CHECK_UI(player->property("position").toInt() <= 35);
        CHECK_UI(QMetaObject::invokeMethod(gallery, "step", Q_ARG(QVariant, false)));
        CHECK_UI(waitUntil([&]{ return player->property("position").toInt() == 0; }));
        CHECK_UI(QMetaObject::invokeMethod(player, "play"));
        CHECK_UI(waitUntil([&]{ return player->property("position").toInt() > 150; }));
        CHECK_UI(QMetaObject::invokeMethod(player, "pause"));
        CHECK_UI(preview("player"));
        auto* seq = qobject_cast<dr::Sequence*>(lib->sequence());
        CHECK_UI(seq && QMetaObject::invokeMethod(gallery,"addClip"));
        CHECK_UI(waitUntil([&]{return seq->progress()<0 && seq->items().size()==1;}));
        auto* sequencePanel=window->findChild<QObject*>("sequencePanel");
        CHECK_UI(sequencePanel && sequencePanel->property("visible").toBool());
        CHECK_UI(preview("sequence"));
        CHECK_UI(QMetaObject::invokeMethod(sequencePanel,"close"));
        CHECK_UI(QMetaObject::invokeMethod(window,"requestQuit"));
        auto* confirmQuit = window->findChild<QObject*>("confirmQuit");
        CHECK_UI(confirmQuit && confirmQuit->property("visible").toBool());
        CHECK_UI(!window->property("quitConfirmed").toBool());
        CHECK_UI(QMetaObject::invokeMethod(confirmQuit,"close"));
        CHECK_UI(seq->render());
        CHECK_UI(window->property("exportBusy").toBool());
        CHECK_UI(QMetaObject::invokeMethod(window,"requestQuit"));
        CHECK_UI(confirmQuit->property("visible").toBool() && !window->property("quitConfirmed").toBool());
        CHECK_UI(QMetaObject::invokeMethod(confirmQuit,"close"));
        seq->cancel();
        CHECK_UI(!window->property("exportBusy").toBool());
        seq->undo();
        CHECK_UI(!seq->dirty());
        const auto selected = lib->clips().first().toMap()["name"].toString();
        CHECK_UI(QMetaObject::invokeMethod(gallery,"startEditing"));
        auto* edit = qobject_cast<dr::Timeline*>(lib->editor());
        CHECK_UI(edit && waitUntil([&]{return edit->waves().size()==2 && !edit->strip().isEmpty();}));
        CHECK_UI(edit->names().last()=="Microphone" && edit->waves().first().toList().size()==1024);
        auto* guide = window->findChild<QObject*>("editorGuide");
        CHECK_UI(guide && guide->property("visible").toBool());
        auto* next = window->findChild<QObject*>("nextHint");
        CHECK_UI(next);
        for (int step=0; step<4; ++step) {
            CHECK_UI(guide->property("step").toInt()==step);
            CHECK_UI(preview("hint-"+QString::number(step)));
            CHECK_UI(QMetaObject::invokeMethod(next,"clicked"));
            qt.processEvents();
        }
        CHECK_UI(waitUntil([&]{return !guide->property("visible").toBool();}));
        CHECK_UI(!app.needsEditorGuide() && settings.load() && settings.settings().general.editorGuideSeen);
        auto* quick = qobject_cast<QQuickWindow*>(window);
        auto* panel = window->findChild<QObject*>("editorPanel");
        auto* viewPort = window->findChild<QQuickItem*>("editorLanes");
        auto* mouse = window->findChild<QQuickItem*>("timelineMouse");
        CHECK_UI(panel && viewPort && mouse);
        auto* micGain = visualChild(quick->contentItem(),"trackVolume1");
        auto* systemGain = visualChild(quick->contentItem(),"trackVolume0");
        CHECK_UI(micGain && systemGain);
        auto* reader = visualChild(quick->contentItem(),"monitorReader1",true);
        CHECK_UI(reader);
        auto* aux = reader->findChild<QMediaPlayer*>("monitorPlayer1");
        CHECK_UI(aux);
        std::fprintf(stderr,"Monitor audio %d video %d, status %d\n",aux->activeAudioTrack(),aux->activeVideoTrack(),int(aux->mediaStatus()));
        CHECK_UI(aux && waitUntil([&]{return aux->activeAudioTrack()==1 && aux->activeVideoTrack()==-1;}));
        CHECK_UI(aux->audioOutput() && aux->audioOutput()->isMuted());
        CHECK_UI(QMetaObject::invokeMethod(player,"play"));
        CHECK_UI(waitUntil([&]{return aux->isPlaying();}));
        CHECK_UI(QMetaObject::invokeMethod(player,"pause"));
        CHECK_UI(waitUntil([&]{return !aux->isPlaying();}));
        auto moveSlider = [&](QQuickItem* slider, int percent) {
            slider->setProperty("value",percent);
            return QMetaObject::invokeMethod(slider,"moved");
        };
        CHECK_UI(moveSlider(micGain,200) && moveSlider(systemGain,20));
        CHECK_UI(edit->state()["gains"].toList()==QVariantList({20,200}));
        CHECK_UI(updater.installBlocked());
        updater.install();
        CHECK_UI(updater.state()=="ready");
        CHECK_UI(qAbs(aux->audioOutput()->volume()-0.6)<0.001 && qAbs(sound->property("volume").toDouble()-0.06)<0.001);
        CHECK_UI(preview("track-levels"));
        QString gainExport;
        const auto gainConnection = QObject::connect(edit,&dr::Timeline::rendered,[&](QUrl url,bool,QString) {gainExport=url.toLocalFile();});
        CHECK_UI(edit->render(false,false,false,-1) && waitUntil([&]{return edit->progress()<0;}));
        QObject::disconnect(gainConnection);
        CHECK_UI(!gainExport.isEmpty());
        const auto outGame = fixture::level(fixture::decode(gainExport,0),600);
        const auto outMic = fixture::level(fixture::decode(gainExport,1),1000);
        std::fprintf(stderr,"Track levels: %.5f, %.5f\n",outGame,outMic);
        CHECK_UI(qAbs(outGame/fixture::level(system,600)-0.2)<0.01 && qAbs(outMic/fixture::level(mic,1000)-2)<0.03);
        edit->undo(); edit->undo();
        CHECK_UI(!edit->dirty());
        const auto point = viewPort->mapToScene(QPointF(viewPort->width()/2,40));
        QWheelEvent wheel(point,quick->mapToGlobal(point.toPoint()),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(quick,&wheel);
        qt.processEvents();
        CHECK_UI(panel->property("zoom").toDouble()>1);
        auto sendMouse = [&](QEvent::Type type, QPointF pos, Qt::MouseButton which) {
            QMouseEvent input(type,pos,pos,quick->mapToGlobal(pos.toPoint()),
                type==QEvent::MouseMove ? Qt::NoButton : which,
                type==QEvent::MouseButtonRelease ? Qt::NoButton : which, Qt::NoModifier);
            QCoreApplication::sendEvent(quick,&input);
            qt.processEvents();
        };
        const auto offset = viewPort->property("contentX").toDouble();
        sendMouse(QEvent::MouseButtonPress,point,Qt::MiddleButton);
        sendMouse(QEvent::MouseMove,point-QPointF(40,0),Qt::MiddleButton);
        sendMouse(QEvent::MouseButtonRelease,point-QPointF(40,0),Qt::MiddleButton);
        CHECK_UI(viewPort->property("contentX").toDouble()>offset+30);
        CHECK_UI(QMetaObject::invokeMethod(panel,"zoomBy",Q_ARG(QVariant,0.5),Q_ARG(QVariant,0)));
        CHECK_UI(edit->split(500) && edit->split(2200));
        sendMouse(QEvent::MouseButtonPress,point,Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease,point,Qt::LeftButton);
        CHECK_UI(panel->property("canRemove").toBool());
        quick->requestActivate();
        qt.processEvents();
        QKeyEvent del(QEvent::KeyPress,Qt::Key_Delete,Qt::NoModifier);
        QCoreApplication::sendEvent(quick,&del);
        qt.processEvents();
        CHECK_UI(edit->length()==edit->duration()-1700);
        edit->undo(); edit->undo(); edit->undo();
        CHECK_UI(!edit->dirty());
        CHECK_UI(QMetaObject::invokeMethod(window->findChild<QObject*>("skipForward"),"clicked"));
        CHECK_UI(player->property("position").toInt()>=2900);
        CHECK_UI(QMetaObject::invokeMethod(window->findChild<QObject*>("skipBack"),"clicked"));
        CHECK_UI(player->property("position").toInt()==0);
        CHECK_UI(edit->split(450) && !edit->split(450));
        CHECK_UI(edit->cut(1,400,900) && edit->cut(-1,1500,2000));
        CHECK_UI(!edit->cut(-1,0,edit->duration()) && edit->duration()-edit->length()==500);
        CHECK_UI(edit->save() && !edit->dirty());
        CHECK_UI(edit->cut(-1,1800,2200) && edit->length()==edit->duration()-700);
        edit->undo();
        CHECK_UI(!edit->dirty() && edit->canRedo());
        edit->redo();
        CHECK_UI(edit->dirty() && edit->load() && !edit->dirty());
        CHECK_UI(QMetaObject::invokeMethod(gallery,"seek",Q_ARG(QVariant,1050)));
        auto* media = qobject_cast<QMediaPlayer*>(player);
        CHECK_UI(media && media->videoSink());
        CHECK_UI(waitUntil([&]{
            const auto v = media->videoSink()->videoFrame();
            return v.isValid() && v.startTime()>=1000000 && v.startTime()<1100000;
        }));
        const auto still = media->videoSink()->videoFrame().toImage();
        CHECK_UI(!still.isNull() && still.pixelColor(still.width()/2,still.height()/2).blue()>70);
        CHECK_UI(waitUntil([&]{return !gallery->property("still").toString().isEmpty();}));
        auto* poster = window->findChild<QQuickItem*>("posterImage");
        CHECK_UI(poster && poster->isVisible());
        const auto center = poster->mapToScene(QPointF(poster->width()/2,poster->height()/2));
        auto* quickWindow = qobject_cast<QQuickWindow*>(window);
        CHECK_UI(waitUntil([&]{
            const auto view = quickWindow->grabWindow();
            return !view.isNull() && view.pixelColor((center*view.devicePixelRatio()).toPoint()).blue()>70;
        }));
        CHECK_UI(preview("editor"));
        auto* editingWindow = qobject_cast<QQuickWindow*>(window);
        editingWindow->resize(760,540);
        CHECK_UI(preview("editor-small"));
        app.themeManager()->setMode("light");
        CHECK_UI(preview("editor-small-light"));
        app.themeManager()->setMode("dark");
        auto* exportDialog = window->findChild<QObject*>("exportDialog");
        CHECK_UI(exportDialog && QMetaObject::invokeMethod(exportDialog,"open"));
        CHECK_UI(preview("export-dialog"));
        CHECK_UI(QMetaObject::invokeMethod(exportDialog,"close"));
        editingWindow->resize(1000,720);
        const auto original = QFileInfo(src).size();
        QString output;
        const auto handle = QObject::connect(edit,&dr::Timeline::rendered,[&](QUrl url,bool,QString error) {
            output = url.toLocalFile();
            if (!error.isEmpty()) qWarning() << error;
        });
        CHECK_UI(edit->render(false,false,false,-1));
        CHECK_UI(!edit->render(false,false,false,-1));
        CHECK_UI(updater.installBlocked());
        edit->cancel();
        CHECK_UI(edit->progress()<0 && output.isEmpty());
        CHECK_UI(!updater.installBlocked());
        CHECK_UI(edit->render(false,false,false,-1));
        CHECK_UI(waitUntil([&]{return edit->progress()<0;}) && !output.isEmpty());
        CHECK_UI(fixture::level(fixture::decode(output,0),600)>0.03);
        const auto muted = fixture::level(fixture::decode(output,1),1000);
        CHECK_UI(muted>=0 && muted<0.001 && fixture::level(fixture::decode(output,1,1700),1000)>0.02);
        QProcess probe;
        probe.start(qt.applicationDirPath()+"/ffprobe.exe",{"-v","error","-show_entries","stream=duration","-of","csv=p=0",output});
        CHECK_UI(probe.waitForFinished(6000));
        const auto lengths = probe.readAllStandardOutput().trimmed().split('\n');
        std::fprintf(stderr,"Export duration (s): %s\n",lengths.join(", ").constData());
        CHECK_UI(lengths.size()==3);
        for (const auto& len : lengths) CHECK_UI(qAbs(len.trimmed().toDouble()-2.5)<0.04);
        CHECK_UI(edit->render(false,true,true,-1));
        CHECK_UI(waitUntil([&]{return edit->progress()<0;}) && output.endsWith(".mkv"));
        const auto combined = fixture::decode(output,0,1700);
        CHECK_UI(fixture::level(combined,600)>0.03 && fixture::level(combined,1000)>0.02);
        CHECK_UI(fixture::decode(output,1).isEmpty());
        CHECK_UI(QMetaObject::invokeMethod(gallery,"renderEdit",Q_ARG(QVariant,true),Q_ARG(QVariant,1)));
        CHECK_UI(waitUntil([&]{return edit->progress()<0;}) && output.endsWith("preview.mp4"));
        const auto solo = fixture::decode(output,0,1700);
        CHECK_UI(fixture::level(solo,1000)>0.02 && fixture::level(solo,600)<0.001);
        CHECK_UI(waitUntil([&]{return player->property("playing").toBool();}));
        CHECK_UI(QMetaObject::invokeMethod(gallery,"returnToSource"));
        CHECK_UI(waitUntil([&]{return !gallery->property("resumePending").toBool();}));
        CHECK_UI(QFileInfo(src).size()==original);
        QObject::disconnect(handle);
        CHECK_UI(QMetaObject::invokeMethod(gallery,"finishEditing"));
        CHECK_UI(!window->property("editing").toBool());
        CHECK_UI(lib->trim(selected, 350, 1900));
        CHECK_UI(!lib->trim(selected, 350, 1900));
        CHECK_UI(updater.installBlocked());
        CHECK_UI(!app.setRecordingDirectory(destinations.path()));
        CHECK_UI(waitUntil([&]{ return lib->progress() < 0; }));
        CHECK_UI(!updater.installBlocked());
        CHECK_UI(lib->clips().size() == 6);
        CHECK_UI(QFileInfo::exists(src));
        auto* view = qobject_cast<QQuickWindow*>(window);
        view->resize(760,540);
        qt.processEvents();
        CHECK_UI(preview("player-small"));
        view->resize(1000,720);
    }
#endif
    CHECK_UI(window->setProperty("currentPage", "Video"));
    qt.processEvents();
    auto* gamesTab = window->findChild<QObject*>("gamesTab");
    CHECK_UI(gamesTab && gamesTab->property("visible").toBool());
    CHECK_UI(QMetaObject::invokeMethod(gamesTab, "clicked"));
    CHECK_UI(window->property("currentPage").toString() == "Games");
    qt.processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    CHECK_UI(!window->findChild<QObject*>("clipPlayer"));
    qt.processEvents();
    auto* talk = window->findChild<QObject*>("talkKey");
    CHECK_UI(talk && talk->property("count").toInt() == 9);
    CHECK_UI(QMetaObject::invokeMethod(talk, "activated", Q_ARG(int, 6)));
    CHECK_UI(QMetaObject::invokeMethod(window, "applyCurrentPage"));
    CHECK_UI(settings.load() && settings.settings().audio.talkKeyIndex == 6);
    CHECK_UI(!app.applySources(-1, 0, 0, 0));
    CHECK_UI(!app.applySources(0, 1, 0, 0));
    CHECK_UI(!app.saveGame(-1, 60, 10, 0));
    CHECK_UI(!app.removeGame(0));
    CHECK_UI(preview("games"));
#ifdef DR_HAS_ENCODING
    if (qEnvironmentVariableIsSet("DR_TEST_GAME_WINDOW")) {
        QProcess child;
        child.start(qt.applicationDirPath() + "/dr_game_source_probe.exe", {"--child"});
        CHECK_UI(child.waitForStarted(5000));
        auto waitUntil = [&](auto ready) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < 5000) {
                qt.processEvents();
                if (ready()) return true;
                QThread::msleep(40);
            }
            return false;
        };
        int row = -1;
        CHECK_UI(waitUntil([&] {
            for (const auto& source : dr::appWindows()) {
                if (source.pid != child.processId() || source.caption != "DesktopReplay capture test") continue;
                app.refreshWindows();
                const auto entries = app.windowLabels();
                if (entries.count(source.label()) != 1) return false;
                row = entries.indexOf(source.label());
                return row >= 0;
            }
            return false;
        }));
        CHECK_UI(app.applySources(row + 1, 1, row + 1, 6));
        CHECK_UI(app.saveGame(row, 30, 8, 0));
        CHECK_UI(app.gameProfiles().size() == 1);
        CHECK_UI(settings.load() && !settings.settings().general.autoEnableReplayBuffer);
        CHECK_UI(app.initialize());
        CHECK_UI(!app.replayActive() && app.sources()["window"].toInt() == row + 1);
        CHECK_UI(app.setRecordingEnabled(true));
        CHECK_UI(waitUntil([&] { return app.replayPacketCount() > 15; }));
        CHECK_UI(app.audioActive() && !app.microphoneActive());
        CHECK_UI(app.recordingStats().value("target").toInt() == 30);
        const int before = app.replayPacketCount();
        CHECK_UI(app.applySources(row + 1, 1, row + 1, 7));
        CHECK_UI(app.replayPacketCount() >= before);
        CHECK_UI(app.saveGame(row, 45, 10, 1));
        CHECK_UI(waitUntil([&] { return app.replayPacketCount() > 15; }));
        CHECK_UI(app.gameProfiles().size() == 1 && app.sources().value("mbps").toInt() == 10);
        CHECK_UI(app.recordingStats().value("target").toInt() == 45);
        CHECK_UI(settings.load() && settings.settings().games.size() == 1 && settings.settings().games.front().fps == 45);
        CHECK_UI(settings.settings().audio.talkKeyIndex == 7 && settings.settings().audio.processMode == 1);
        QString savedPath;
        auto connection = QObject::connect(&app, &dr::Application::replaySaveFinished,
            [&](bool ok, const QString&, const QString& file) { if (ok) savedPath = file; });
        CHECK_UI(app.saveReplay(1));
        CHECK_UI(waitUntil([&] { return !savedPath.isEmpty(); }));
        QObject::disconnect(connection);
        CHECK_UI(QFileInfo(savedPath).size() > 0 && QFileInfo(savedPath).canonicalPath() == QDir(directory.path()).canonicalPath());
        child.terminate();
        CHECK_UI(child.waitForFinished(3000));
        CHECK_UI(waitUntil([&]{ return !app.replayActive(); }));
        CHECK_UI(!app.setRecordingEnabled(true));
        CHECK_UI(!app.replayActive());
        CHECK_UI(app.applySources(0, 0, 0, 6));
        CHECK_UI(app.removeGame(0));
        CHECK_UI(app.gameProfiles().isEmpty());
        app.shutdown();
        std::puts("Game profile: 30 -> 45 FPS; key kept history; closed source blocked restart");
    }
#endif
    CHECK_UI(window->setProperty("currentPage", "Replay/Buffer"));
    qt.processEvents();
    auto* estimate = window->findChild<QObject*>("historyEstimate");
    CHECK_UI(estimate && !estimate->property("value").toString().isEmpty());
    CHECK_UI(app.applyReplayBufferSettings(360, 512));
    CHECK_UI(settings.load() && settings.settings().replayBuffer.memoryLimitMiB == 512);
    CHECK_UI(app.recordingStats().value("limitMiB").toInt() == 512);
    app.sessionLocked(true);
    CHECK_UI(!app.setRecordingEnabled(true));
    app.sessionLocked(false);
    CHECK_UI(!app.replayActive());
    CHECK_UI(preview("buffer"));
    CHECK_UI(window->setProperty("currentPage", "Settings/App"));
    qt.processEvents();
    const auto report = app.diagnosticReport();
    const auto summary = QJsonDocument::fromJson(report.toUtf8()).object();
    CHECK_UI(summary["version"].toString()==app.version() && summary["limitMiB"].toInt()==512);
    CHECK_UI(!report.contains(directory.path()) && !report.contains("private-microphone"));
    for (auto it=summary.constBegin(); it!=summary.constEnd(); ++it)
        CHECK_UI(it.key()=="version" || it.value().isDouble() || it.value().isBool());
    auto* summaryLabel = window->findChild<QObject*>("recordingSummary");
    CHECK_UI(summaryLabel && summaryLabel->property("text").toString()==app.recordingSummary());
    if (qt.platformName()=="offscreen") {
        auto* copy = window->findChild<QObject*>("copyDiagnostics");
        CHECK_UI(copy && QMetaObject::invokeMethod(copy,"clicked"));
        CHECK_UI(qt.clipboard()->text()==report);
    }
    if (!previews.isEmpty()) {
        auto* scroll = window->findChild<QObject*>("settingsScroll");
        CHECK_UI(scroll);
        auto* viewport = scroll->property("contentItem").value<QObject*>();
        CHECK_UI(viewport);
        viewport->setProperty("contentY", viewport->property("contentHeight").toDouble()
                              - viewport->property("height").toDouble());
        CHECK_UI(preview("diagnostics"));
        viewport->setProperty("contentY", 0);
    }
    CHECK_UI(window->setProperty("currentPage", "Video"));
    qt.processEvents();
    auto* profile = window->findChild<QObject*>("videoPerformanceProfile");
    auto* fps = window->findChild<QObject*>("videoFrameRate");
    auto* apply = window->findChild<QObject*>("applyVideoSettings");
    CHECK_UI(profile && fps && apply);
    CHECK_UI(profile->property("count").toInt() == 3 && fps->property("count").toInt() == 3);
    CHECK_UI(!apply->property("enabled").toBool());
    auto click = [&](QObject* item) {
        if (!item || !item->property("enabled").toBool()) return false;
        const bool ok = QMetaObject::invokeMethod(item, "clicked");
        qt.processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return ok;
    };
    if (qEnvironmentVariableIsSet("DR_TEST_GPU_CHECK")) {
        auto* test = window->findChild<QObject*>("checkHardware");
        CHECK_UI(test && click(test));
        CHECK_UI(app.videoCheck().value("running").toBool());
        QElapsedTimer clock;
        clock.start();
        while (app.videoCheck().value("running").toBool() && clock.elapsed() < 25000) {
            qt.processEvents();
            QThread::msleep(20);
        }
        qt.processEvents();
        const auto result = app.videoCheck();
        std::printf("GPU check: %s %dx%d %d/%d FPS, %d Mbps\n",
            qPrintable(result.value("encoder").toString()), result.value("width").toInt(),
            result.value("height").toInt(), result.value("measured").toInt(),
            result.value("fps").toInt(), result.value("bitrate").toInt());
        CHECK_UI(!result.value("encoder").toString().isEmpty());
        CHECK_UI(preview("recommendation"));
        CHECK_UI(click(window->findChild<QObject*>("useRecommendation")));
        CHECK_UI(profile->property("currentIndex").toInt() == 2);
        CHECK_UI(fps->property("currentValue").toInt() == result.value("fps").toInt());
        CHECK_UI(settings.load() && dr::performanceProfile(settings.settings().video.preset) == dr::PerformanceProfile::Balanced);
        CHECK_UI(QMetaObject::invokeMethod(window, "discardCurrentPage"));
        CHECK_UI(!apply->property("enabled").toBool());
    }
    const auto activate = [](QObject* control, int index) {
        return QMetaObject::invokeMethod(control, "activated", Q_ARG(int, index));
    };
    for (const int index : {0, 2, 1}) {
        const int original = app.videoProfileIndex();
        const int originalFps = app.videoFps();
        CHECK_UI(activate(profile, index));
        CHECK_UI(activate(fps, 1));
        CHECK_UI(apply->property("enabled").toBool());
        CHECK_UI(QMetaObject::invokeMethod(window, "discardCurrentPage"));
        CHECK_UI(profile->property("currentIndex").toInt() == original);
        CHECK_UI(fps->property("currentValue").toInt() == originalFps);
        CHECK_UI(!apply->property("enabled").toBool());
        CHECK_UI(settings.load() && int(dr::performanceProfile(settings.settings().video.preset)) == original);
        CHECK_UI(activate(profile, index));
        CHECK_UI(activate(fps, 1));
        CHECK_UI(profile->property("currentIndex").toInt() == index);
        CHECK_UI(fps->property("currentValue").toInt() == 45);
        if (index == 2) {
            QVariant saved;
            CHECK_UI(QMetaObject::invokeMethod(window, "applyCurrentPage", Q_RETURN_ARG(QVariant, saved)));
            CHECK_UI(saved.toBool());
        } else {
            CHECK_UI(QMetaObject::invokeMethod(apply, "clicked"));
        }
        qt.processEvents();
        CHECK_UI(!apply->property("enabled").toBool());
        CHECK_UI(app.videoProfileIndex() == index && app.videoFps() == 45);
        dr::SettingsManager reloaded(path);
        CHECK_UI(reloaded.load());
        CHECK_UI(int(dr::performanceProfile(reloaded.settings().video.preset)) == index);
        CHECK_UI(reloaded.settings().video.fps == 45);
    }
    CHECK_UI(window->setProperty("currentPage", "Replay/Export"));
    if (!previews.isEmpty()) {
        QEventLoop delay;
        QTimer::singleShot(3500, &delay, &QEventLoop::quit);
        delay.exec();
    }
    qt.processEvents();
    auto* editor = window->findChild<QQuickItem*>("settingsPresets");
    CHECK_UI(editor && editor->isVisible());
    auto* add = editor->findChild<QObject*>("addDuration");
    auto* minutes = editor->findChild<QObject*>("durationMinutes");
    auto* seconds = editor->findChild<QObject*>("durationSeconds");
    auto* confirm = editor->findChild<QObject*>("confirmDuration");
    CHECK_UI(add && minutes && seconds && confirm);
    CHECK_UI(preview("durations"));
    CHECK_UI(click(add));
    CHECK_UI(!confirm->property("enabled").toBool());
    minutes->setProperty("text", "1");
    CHECK_UI(!confirm->property("enabled").toBool()); // 1 minute already exists.
    seconds->setProperty("text", "60");
    CHECK_UI(!confirm->property("enabled").toBool());
    seconds->setProperty("text", "15");
    CHECK_UI(preview("new-duration"));
    CHECK_UI(click(confirm));
    CHECK_UI(app.replayPresets().last() == 75);
    CHECK_UI(click(visualChild(editor, "editDuration_75")));
    minutes->setProperty("text", "0");
    seconds->setProperty("text", "90");
    CHECK_UI(click(confirm));
    CHECK_UI(app.replayPresets().last() == 90);
    CHECK_UI(click(visualChild(editor, "removeDuration_90")));
    CHECK_UI(app.replayPresets() == initial.selectiveSave.presetsSeconds);
    for (int n : {1, 5, 15, 25, 30, 1800}) {
        CHECK_UI(click(add));
        seconds->setProperty("text", QString::number(n));
        CHECK_UI(click(confirm));
    }
    CHECK_UI(!add->property("enabled").toBool());
    CHECK_UI(settings.load() && settings.settings().selectiveSave.presetsSeconds == app.replayPresets());
    CHECK_UI(app.replayPresets().size() == 10);
    CHECK_UI(click(visualChild(editor, "removeDuration_1800")));
    CHECK_UI(add->property("enabled").toBool());
    CHECK_UI(settings.load() && settings.settings().selectiveSave.presetsSeconds.size() == 9);
    // Both editors must work with a live model, including its empty state.
    app.selectiveSaveRequested();
    qt.processEvents();
    auto* menu = window->findChild<QQuickItem*>("menuPresets");
    CHECK_UI(menu);
    auto* dialog = window->findChild<QObject*>("durationDialog");
    CHECK_UI(dialog && dialog->setProperty("editPresets", true));
    qt.processEvents();
    CHECK_UI(menu->isVisible());
    CHECK_UI(preview("duration-menu"));
    CHECK_UI(click(menu->findChild<QObject*>("addDuration")));
    auto* field = menu->findChild<QObject*>("durationSeconds");
    CHECK_UI(field && field->setProperty("text", "99"));
    CHECK_UI(QMetaObject::invokeMethod(field, "accepted"));
    qt.processEvents();
    CHECK_UI(app.replayPresets().last() == 99);
    CHECK_UI(dialog->property("presetSeconds").toInt() == 99);
    for (int i = 10; i > 0; --i) {
        const auto last = app.replayPresets().last();
        std::printf("Removing %d at count %d\n", last, i);
        CHECK_UI(click(visualChild(menu, QStringLiteral("removeDuration_%1").arg(last))));
        if (app.replayPresets().size() != i - 1)
            qWarning() << "After removal" << app.replayPresets() << menu->property("failure");
        CHECK_UI(app.replayPresets().size() == i - 1);
    }
    CHECK_UI(dialog->property("mode").toString() == "custom");
    CHECK_UI(settings.load() && settings.settings().selectiveSave.presetsSeconds.isEmpty());
    return 0;
}
