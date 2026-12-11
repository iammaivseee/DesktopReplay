#include "diagnostics/Logger.hpp"

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QtGlobal>

#include <cstdio>
#include <mutex>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace dr::logging {
namespace {

constexpr std::size_t kMaxFileBytes = 5 * 1024 * 1024;
constexpr std::size_t kMaxFiles = 5;

std::mutex g_mutex;
std::shared_ptr<spdlog::logger> g_logger;
QString g_logFile;
bool g_qtHandlerInstalled = false;

QString logFileName()
{
    return QStringLiteral("desktopreplay.log");
}

}  // namespace

QString defaultDirectory()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return QDir(base).filePath(QStringLiteral("logs"));
}

bool initialize(const QString& directory, spdlog::level::level_enum level)
{
    std::lock_guard lock(g_mutex);

    const QString target = directory.isEmpty() ? defaultDirectory() : directory;
    if (!QDir().mkpath(target)) {
        std::fprintf(stderr, "DesktopReplay: cannot create log directory\n");
        return false;
    }

    const QString filePath = QDir(target).filePath(logFileName());

    try {
        auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
#ifdef _WIN32
            filePath.toStdWString(), kMaxFileBytes, kMaxFiles);
#else
            filePath.toStdString(), kMaxFileBytes, kMaxFiles);
#endif

        std::vector<spdlog::sink_ptr> sinks{fileSink};

#ifdef _WIN32
        if (::GetConsoleWindow() != nullptr) {
            sinks.push_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
        }
#endif

        auto created = std::make_shared<spdlog::logger>("desktopreplay", sinks.begin(), sinks.end());
        created->set_level(level);
        created->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [%t] %v");
        // Log volume is low; flushing each message keeps the file useful even if
        // the process is terminated without a clean shutdown.
        created->flush_on(spdlog::level::info);

        spdlog::drop("desktopreplay");
        spdlog::register_logger(created);

        g_logger = std::move(created);
        g_logFile = filePath;
    } catch (const spdlog::spdlog_ex& error) {
        std::fprintf(stderr, "DesktopReplay: logger initialisation failed: %s\n", error.what());
        return false;
    }

    g_logger->info("Log file: {}", QFileInfo(filePath).absoluteFilePath().toStdString());
    return true;
}

void shutdown()
{
    std::lock_guard lock(g_mutex);
    if (g_logger) {
        g_logger->flush();
    }
    spdlog::shutdown();
    g_logger.reset();
}

std::shared_ptr<spdlog::logger> logger()
{
    std::lock_guard lock(g_mutex);
    if (!g_logger) {
        // Fallback logger so early or shutdown-time messages are not lost.
        auto fallback = spdlog::default_logger();
        if (!fallback) {
            fallback = std::make_shared<spdlog::logger>("desktopreplay-fallback");
        }
        return fallback;
    }
    return g_logger;
}

QString currentFile()
{
    std::lock_guard lock(g_mutex);
    return g_logFile;
}

void installQtMessageHandler()
{
    if (g_qtHandlerInstalled) {
        return;
    }
    g_qtHandlerInstalled = true;

    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& message) {
        static thread_local bool inHandler = false;
        if (inHandler) {
            return;
        }
        inHandler = true;

        const auto text = message.toStdString();
        const char* category = context.category != nullptr ? context.category : "qt";

        switch (type) {
        case QtDebugMsg:
            logger()->debug("[{}] {}", category, text);
            break;
        case QtInfoMsg:
            logger()->info("[{}] {}", category, text);
            break;
        case QtWarningMsg:
            logger()->warn("[{}] {}", category, text);
            break;
        case QtCriticalMsg:
            logger()->error("[{}] {}", category, text);
            break;
        case QtFatalMsg:
            logger()->critical("[{}] {}", category, text);
            break;
        }

        inHandler = false;
    });
}

}  // namespace dr::logging
