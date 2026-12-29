#include "app/Application.hpp"
#include "app/UpdateChecker.hpp"
#include "diagnostics/Logger.hpp"

#include <QApplication>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QIcon>
#include <QCursor>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTranslator>
#include <QLocale>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <dwmapi.h>
#include <windows.h>
#include <wtsapi32.h>
#include "app/RecorderInstance.hpp"
#include <QAbstractNativeEventFilter>

class SessionWatcher final : public QAbstractNativeEventFilter {
public:
    SessionWatcher(HWND window, dr::Application& app) : m_window(window), m_app(app) {
        if (m_window && WTSRegisterSessionNotification(m_window, NOTIFY_FOR_THIS_SESSION))
            QCoreApplication::instance()->installNativeEventFilter(this);
        else {
            m_window = nullptr;
            DR_LOG_WARN("Session lock notifications unavailable");
        }
    }
    ~SessionWatcher() override {
        if (m_window) {
            QCoreApplication::instance()->removeNativeEventFilter(this);
            WTSUnRegisterSessionNotification(m_window);
        }
    }
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
        const auto* msg = static_cast<MSG*>(message);
        if (msg && msg->hwnd == m_window && msg->message == WM_WTSSESSION_CHANGE
            && (msg->wParam == WTS_SESSION_LOCK || msg->wParam == WTS_SESSION_UNLOCK)) {
            QMetaObject::invokeMethod(&m_app, [this, locked = msg->wParam == WTS_SESSION_LOCK] {
                m_app.sessionLocked(locked);
            }, Qt::QueuedConnection);
        }
        return false;
    }
private:
    HWND m_window;
    dr::Application& m_app;
};
#endif

#include <cstdlib>

int main(int argc, char* argv[])
{
    QApplication qtApplication(argc, argv);
    qtApplication.setQuitOnLastWindowClosed(false);

    QCoreApplication::setOrganizationName(QStringLiteral("DesktopReplay"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("desktopreplay.local"));
    QCoreApplication::setApplicationName(QStringLiteral("DesktopReplay"));
    qtApplication.setWindowIcon(QIcon(QStringLiteral(":/logo.png")));
    QCoreApplication::setApplicationVersion(QStringLiteral(DR_APP_VERSION));

#ifdef Q_OS_WIN
    dr::RecorderInstance instance(L"Local\\DesktopReplay.Recorder.8C44943A");
    if (!instance.valid()) return EXIT_FAILURE;
    if (!instance.owner()) {
        if (!qtApplication.arguments().contains("--background")) instance.activate();
        return EXIT_SUCCESS;
    }
#endif
    dr::logging::initialize(dr::logging::defaultDirectory());
    dr::logging::installQtMessageHandler();

    DR_LOG_INFO("DesktopReplay {} starting on Qt {}", DR_APP_VERSION, qVersion());

    QQuickStyle::setStyle(QStringLiteral("Basic"));

    dr::SettingsManager startupSettings(dr::SettingsManager::defaultFilePath());
    startupSettings.load();
    const auto language = startupSettings.settings().general.language;
    QTranslator translator;
    bool russian = language == dr::Language::Russian ||
        (language == dr::Language::System && QLocale::system().language() == QLocale::Russian);
    if (russian && translator.load(QStringLiteral(":/translations/desktopreplay_ru.qm")))
        qtApplication.installTranslator(&translator);

    dr::Application application;
    if (!application.initialize()) {
        DR_LOG_CRITICAL("Application initialisation failed");
        dr::logging::shutdown();
        return EXIT_FAILURE;
    }

    QNetworkAccessManager updateNetwork;
    dr::UpdateChecker updater(updateNetwork, QCoreApplication::applicationVersion());
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("updater"), &updater);
    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    engine.rootContext()->setContextProperty(QStringLiteral("trayAvailable"), trayAvailable);
    engine.rootContext()->setContextProperty(QStringLiteral("startInBackground"), trayAvailable && qtApplication.arguments().contains(QStringLiteral("--background")));
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &application);
    engine.rootContext()->setContextProperty(QStringLiteral("themeManager"), application.themeManager());

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &qtApplication,
        []() {
            DR_LOG_CRITICAL("Failed to create the QML user interface");
            QCoreApplication::exit(EXIT_FAILURE);
        },
        Qt::QueuedConnection);

    QObject::connect(&application, &dr::Application::languageChanged, &engine, [&]() {
        qtApplication.removeTranslator(&translator);
        const QString selected = application.language();
        russian = selected == QStringLiteral("russian") ||
            (selected == QStringLiteral("system") && QLocale::system().language() == QLocale::Russian);
        if (russian && translator.load(QStringLiteral(":/translations/desktopreplay_ru.qm")))
            qtApplication.installTranslator(&translator);
        engine.retranslate();
    });

    engine.loadFromModule("DesktopReplay", "Main");
    if (engine.rootObjects().isEmpty()) {
        DR_LOG_CRITICAL("No root QML object was created");
        dr::logging::shutdown();
        return EXIT_FAILURE;
    }

    auto* mainWindow = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
#ifdef Q_OS_WIN
    if (mainWindow) instance.listen(mainWindow, [mainWindow] {
        if (mainWindow->visibility() == QWindow::Minimized) mainWindow->showNormal();
        else mainWindow->show();
        mainWindow->raise();
        mainWindow->requestActivate();
    });
#endif
    if (mainWindow && trayAvailable) {
        // A hidden window should not retain its Qt Quick scene and render targets.
        mainWindow->setPersistentGraphics(false);
        mainWindow->setPersistentSceneGraph(false);
        QObject::connect(mainWindow, &QWindow::visibleChanged, mainWindow, [mainWindow](bool visible) {
            if (!visible) mainWindow->releaseResources();
        });
    }
    QMenu trayMenu;
    const auto applyTrayTheme = [&]() {
        trayMenu.setStyleSheet(application.themeManager()->isDark()
            ? QStringLiteral("QMenu { background: #252525; color: #f2f2f2; border: 1px solid #555; padding: 4px; } QMenu::item { padding: 7px 28px 7px 12px; } QMenu::item:selected { background: #454545; }")
            : QStringLiteral("QMenu { background: #ffffff; color: #202020; border: 1px solid #cccccc; padding: 4px; } QMenu::item { padding: 7px 28px 7px 12px; } QMenu::item:selected { background: #e5e5e5; }"));
    };
    applyTrayTheme();
    QObject::connect(application.themeManager(), &dr::ThemeManager::modeChanged, &trayMenu, applyTrayTheme);
    QSystemTrayIcon tray(QIcon(QStringLiteral(":/logo.png")));
    if (trayAvailable && mainWindow) {
        tray.setToolTip(QStringLiteral("DesktopReplay"));
        auto* showAction = trayMenu.addAction(russian ? QStringLiteral("Открыть") : QStringLiteral("Open"));
        auto* recordingAction = trayMenu.addAction(QString());
        const auto updateRecordingAction = [recordingAction, &application, &russian]() {
            recordingAction->setText(application.replayActive()
                ? (russian ? QStringLiteral("Выключить захват") : QStringLiteral("Stop capture"))
                : (russian ? QStringLiteral("Включить захват") : QStringLiteral("Start capture")));
        };
        QObject::connect(recordingAction, &QAction::triggered, &trayMenu, [updateRecordingAction, &application]() {
            application.setRecordingEnabled(!application.replayActive());
            updateRecordingAction();
        });
        QObject::connect(&application, &dr::Application::replayStatsChanged, &trayMenu, updateRecordingAction);
        updateRecordingAction();
        auto* instantAction = trayMenu.addAction(russian ? QStringLiteral("Сохранить запись") : QStringLiteral("Save replay"));
        auto* selectiveAction = trayMenu.addAction(russian ? QStringLiteral("Выбрать длительность…") : QStringLiteral("Choose duration…"));
        QObject::connect(instantAction, &QAction::triggered, &application, &dr::Application::saveInstantReplay);
        QObject::connect(selectiveAction, &QAction::triggered, &application, &dr::Application::requestSelectiveSave);
        auto* updatesAction = trayMenu.addAction(QString());
        const auto refreshUpdates = [updatesAction, &updater, &russian, &tray]() {
            QString label = updater.version().isEmpty()
                ? (russian ? QStringLiteral("Обновления…") : QStringLiteral("Updates…"))
                : (russian ? QStringLiteral("Обновление до %1…") : QStringLiteral("Update to %1…")).arg(updater.version());
            if (updater.state() == "downloading" && updater.size() > 0) {
                label = (russian ? QStringLiteral("Загрузка обновления · %1%") : QStringLiteral("Downloading update · %1%"))
                            .arg(100 * updater.received() / updater.size());
            } else if (updater.state() == "verifying") {
                label = russian ? QStringLiteral("Проверка установщика…") : QStringLiteral("Verifying installer…");
            } else if (updater.state() == "ready") {
                label = (russian ? QStringLiteral("Установить версию %1…") : QStringLiteral("Install version %1…")).arg(updater.version());
            } else if (updater.state() == "downloadFailed") {
                label = russian ? QStringLiteral("Ошибка обновления…") : QStringLiteral("Update failed…");
            }
            updatesAction->setText(label);
            tray.setToolTip(updater.version().isEmpty() ? QStringLiteral("DesktopReplay")
                                                         : QStringLiteral("DesktopReplay\n") + label);
        };
        refreshUpdates();
        QObject::connect(&updater, &dr::UpdateChecker::changed, &trayMenu, refreshUpdates);
        QObject::connect(&updater, &dr::UpdateChecker::progressChanged, &trayMenu, refreshUpdates);
        auto* quitAction = trayMenu.addAction(russian ? QStringLiteral("Выход") : QStringLiteral("Quit"));
        QObject::connect(&application, &dr::Application::languageChanged, &trayMenu, [=, &russian]() {
            refreshUpdates();
            updateRecordingAction();
            showAction->setText(russian ? QStringLiteral("Открыть") : QStringLiteral("Open"));
            instantAction->setText(russian ? QStringLiteral("Сохранить запись") : QStringLiteral("Save replay"));
            selectiveAction->setText(russian ? QStringLiteral("Выбрать длительность…") : QStringLiteral("Choose duration…"));
            quitAction->setText(russian ? QStringLiteral("Выход") : QStringLiteral("Quit"));
        });
        const auto showWindow = [mainWindow]() { mainWindow->showNormal(); mainWindow->raise(); mainWindow->requestActivate(); };
        const auto showUpdates = [showWindow, mainWindow]() {
            showWindow();
            QMetaObject::invokeMethod(mainWindow, "showUpdates");
        };
        QObject::connect(updatesAction, &QAction::triggered, mainWindow, showUpdates);
        QObject::connect(&tray, &QSystemTrayIcon::messageClicked, mainWindow, showUpdates);
        QObject::connect(&updater, &dr::UpdateChecker::updateAvailable, &tray, [&](const QString& version) {
            tray.showMessage(QStringLiteral("DesktopReplay"),
                (russian ? QStringLiteral("Доступна версия %1. Нажмите, чтобы открыть обновления.")
                         : QStringLiteral("Version %1 is available. Click to view updates.")).arg(version));
        });
        QObject::connect(&updater, &dr::UpdateChecker::readyToInstall, &tray, [&](const QString& version) {
            if (!mainWindow->isActive()) tray.showMessage(QStringLiteral("DesktopReplay"),
                (russian ? QStringLiteral("Версия %1 проверена и готова к установке.")
                         : QStringLiteral("Version %1 is verified and ready to install.")).arg(version));
        });
        QObject::connect(showAction, &QAction::triggered, mainWindow, showWindow);
        QObject::connect(quitAction, &QAction::triggered, mainWindow, [mainWindow] {
            QMetaObject::invokeMethod(mainWindow, "requestQuit");
        });
        QObject::connect(&tray, &QSystemTrayIcon::activated, mainWindow, [showWindow, &trayMenu](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Context) {
                trayMenu.popup(QCursor::pos());
            } else if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                showWindow();
            }
        });
        tray.show();
    } else {
        qtApplication.setQuitOnLastWindowClosed(true);
    }

#ifdef Q_OS_WIN
    SessionWatcher session(mainWindow ? reinterpret_cast<HWND>(mainWindow->winId()) : nullptr, application);
    // Match the native title bar to the in-app theme; QML controls cannot
    // reach the non-client area.
    if (auto* rootWindow = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst())) {
        const auto applyTitleBar = [rootWindow](bool dark) {
            const HWND handle = reinterpret_cast<HWND>(rootWindow->winId());
            const BOOL value = dark ? TRUE : FALSE;
            DwmSetWindowAttribute(handle, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &value,
                                  sizeof(value));
        };
        applyTitleBar(application.themeManager()->isDark());
        QObject::connect(application.themeManager(), &dr::ThemeManager::modeChanged, rootWindow,
                         [applyTitleBar, &application]() {
                             applyTitleBar(application.themeManager()->isDark());
                         });
    }
#endif

    updater.start();
    const int exitCode = qtApplication.exec();
    application.shutdown();
    DR_LOG_INFO("DesktopReplay exiting with code {}", exitCode);
    dr::logging::shutdown();
    return exitCode;
}
