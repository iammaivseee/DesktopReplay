#include "app/Application.hpp"
#include "app/UpdateChecker.hpp"
#include "diagnostics/Logger.hpp"
#include <QApplication>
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
#include <cstdio>

#define CHECK_UI(expr) do { if (!(expr)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

static QQuickItem* visualChild(QQuickItem* parent, const QString& name)
{
    if (!parent || !parent->isVisible()) return nullptr;
    if (parent->objectName() == name) return parent;
    for (auto* item : parent->childItems())
        if (auto* match = visualChild(item, name)) return match;
    return nullptr;
}

int main(int argc, char** argv)
{
    QApplication qt(argc, argv);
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
    initial.video.nativeResolution = true;
    settings.setSettings(initial);
    CHECK_UI(settings.save());

    // Load the controller without initialize(), which starts system services.
    dr::Application app(settings);
    if (app.videoMonitorIds().isEmpty()) return 77;
    QNetworkAccessManager network;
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
    auto preview = [&](const QString& name) {
        if (previews.isEmpty()) return true;
        auto* view = qobject_cast<QQuickWindow*>(window);
        qt.processEvents();
        return view && view->grabWindow().save(QDir(previews).filePath(name + ".png"));
    };
    CHECK_UI(window->setProperty("currentPage", "Games"));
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
    auto click = [&](QObject* item) {
        if (!item || !item->property("enabled").toBool()) return false;
        const bool ok = QMetaObject::invokeMethod(item, "clicked");
        qt.processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return ok;
    };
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
