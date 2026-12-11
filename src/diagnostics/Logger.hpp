#pragma once

#include <spdlog/common.h>
#include <spdlog/spdlog.h>

#include <QString>

#include <memory>

namespace dr::logging {

// Initialises the process-wide logger. Creates the log directory if needed and
// keeps a rotating set of log files so disk usage stays bounded.
bool initialize(const QString& directory = QString(), spdlog::level::level_enum level = spdlog::level::info);

void shutdown();

std::shared_ptr<spdlog::logger> logger();

QString defaultDirectory();

QString currentFile();

// Routes Qt's own warnings into the same log. Installed once during startup.
void installQtMessageHandler();

}  // namespace dr::logging

#define DR_LOG_TRACE(...) ::dr::logging::logger()->trace(__VA_ARGS__)
#define DR_LOG_DEBUG(...) ::dr::logging::logger()->debug(__VA_ARGS__)
#define DR_LOG_INFO(...) ::dr::logging::logger()->info(__VA_ARGS__)
#define DR_LOG_WARN(...) ::dr::logging::logger()->warn(__VA_ARGS__)
#define DR_LOG_ERROR(...) ::dr::logging::logger()->error(__VA_ARGS__)
#define DR_LOG_CRITICAL(...) ::dr::logging::logger()->critical(__VA_ARGS__)
