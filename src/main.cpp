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

    QQmlApplicationEngine engine;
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
        const auto updateRecordingAction = [&]() {
            recordingAction->setText(application.replayActive()
                ? (russian ? QStringLiteral("Выключить захват") : QStringLiteral("Stop capture"))
                : (russian ? QStringLiteral("Включить захват") : QStringLiteral("Start capture")));
        };
        QObject::connect(recordingAction, &QAction::triggered, &application, [&]() {
            application.setRecordingEnabled(!application.replayActive());
            updateRecordingAction();
        });
        QObject::connect(&application, &dr::Application::replayStatsChanged, &trayMenu, updateRecordingAction);
        updateRecordingAction();
        auto* instantAction = trayMenu.addAction(russian ? QStringLiteral("Сохранить запись") : QStringLiteral("Save replay"));
        auto* selectiveAction = trayMenu.addAction(russian ? QStringLiteral("Выбрать длительность…") : QStringLiteral("Choose duration…"));
        QObject::connect(instantAction, &QAction::triggered, &application, &dr::Application::saveInstantReplay);
        QObject::connect(selectiveAction, &QAction::triggered, &application, &dr::Application::requestSelectiveSave);
        auto* quitAction = trayMenu.addAction(russian ? QStringLiteral("Выход") : QStringLiteral("Quit"));
        QObject::connect(&application, &dr::Application::languageChanged, &trayMenu, [&]() {
            updateRecordingAction();
            showAction->setText(russian ? QStringLiteral("Открыть") : QStringLiteral("Open"));
            instantAction->setText(russian ? QStringLiteral("Сохранить запись") : QStringLiteral("Save replay"));
            selectiveAction->setText(russian ? QStringLiteral("Выбрать длительность…") : QStringLiteral("Choose duration…"));
            quitAction->setText(russian ? QStringLiteral("Выход") : QStringLiteral("Quit"));
        });
        const auto showWindow = [mainWindow]() { mainWindow->showNormal(); mainWindow->raise(); mainWindow->requestActivate(); };
        QObject::connect(showAction, &QAction::triggered, mainWindow, showWindow);
        QObject::connect(quitAction, &QAction::triggered, &qtApplication, &QCoreApplication::quit);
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

    dr::checkForUpdates(&qtApplication, &russian);
    const int exitCode = qtApplication.exec();
    application.shutdown();
    DR_LOG_INFO("DesktopReplay exiting with code {}", exitCode);
    dr::logging::shutdown();
    return exitCode;
}
