#include "replay/ReplayExporter.hpp"

#include "diagnostics/Logger.hpp"
#include "replay/ReplayNaming.hpp"
#include "replay/ReplaySelection.hpp"
#include "replay/ReplayDiskSpace.hpp"
#include "replay/SnapshotExporter.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <utility>

namespace dr {

ReplayExporter::ReplayExporter(QObject* parent)
    : QObject(parent)
    , m_thread([this]() { workerLoop(); })
{
}

ReplayExporter::~ReplayExporter()
{
    shutdown();
}

quint64 ReplayExporter::enqueue(ReplayExportJob job)
{
    std::lock_guard lock(m_mutex);
    if (m_shutdown || m_queue.size() >= kMaxQueued) {
        return 0;
    }
    job.id = m_nextId++;
    const quint64 id = job.id;
    m_queue.push_back(std::move(job));
    m_cv.notify_one();
    return id;
}

int ReplayExporter::pendingJobs() const
{
    std::lock_guard lock(m_mutex);
    return static_cast<int>(m_queue.size());
}

void ReplayExporter::shutdown()
{
    {
        std::lock_guard lock(m_mutex);
        if (m_shutdown) {
            return;
        }
        m_shutdown = true;
    }
    m_cv.notify_all();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void ReplayExporter::workerLoop()
{
    for (;;) {
        ReplayExportJob job;
        {
            std::unique_lock lock(m_mutex);
            m_cv.wait(lock, [this]() { return m_shutdown || !m_queue.empty(); });
            if (m_queue.empty()) {
                if (m_shutdown) {
                    return;
                }
                continue;
            }
            job = std::move(m_queue.front());
            m_queue.pop_front();
        }
        runJob(job);
    }
}

void ReplayExporter::runJob(const ReplayExportJob& job)
{
    const double actualSeconds = frozenReplayDuration(job);

    QDir directory(job.outputDirectory);
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        emit exportFinished(job.id, false,
                            tr("Cannot create the export directory: %1").arg(job.outputDirectory),
                            QString(), job.requestedSeconds, actualSeconds);
        return;
    }

    const quint64 required = estimatedReplayBytes(job);
    const qint64 available = replayAvailableBytes(job.outputDirectory);
    if (insufficientReplaySpace(available, required)) {
        emit exportFinished(job.id, false, replayInsufficientSpaceMessage(available, required),
                            QString(), job.requestedSeconds, actualSeconds);
        return;
    }

    const QString finalPath = uniqueReplayPath(job.outputDirectory, job.fileNameBase, job.extension);
    const QString temporaryPath = finalPath + QStringLiteral(".part");
    emit exportStarted(job.id, finalPath);

    QString error;
    bool success = exportSnapshot(job.packets, job.streamInfo, job.audioPackets, job.audioInfo,
                                  job.audioStartPts, temporaryPath, job.formatName, &error, job.micPackets);
    if (success && job.reservedBytes) {
        const auto freeAfterWrite = replayAvailableBytes(job.outputDirectory);
        if (insufficientReplaySpace(freeAfterWrite, job.reservedBytes)) {
            error = replayInsufficientSpaceMessage(freeAfterWrite, job.reservedBytes);
            success = false;
        }
    }
    if (success) {
        if (!QFile::rename(temporaryPath, finalPath)) {
            // A stale file may have appeared between the unique-name check and
            // the rename; never overwrite it.
            const QString fallback =
                uniqueReplayPath(job.outputDirectory, job.fileNameBase, job.extension);
            if (QFile::rename(temporaryPath, fallback)) {
                DR_LOG_INFO("Replay export completed: {} ({} packets, {:.1f} s)",
                            fallback.toStdString(), job.packets.size(), actualSeconds);
                emit exportFinished(job.id, true, QString(), fallback, job.requestedSeconds,
                                    actualSeconds);
                return;
            }
            error = tr("Cannot rename the temporary file to the final name");
            success = false;
            QFile::remove(temporaryPath);
        }
    } else {
        QFile::remove(temporaryPath);
    }

    if (success) {
        DR_LOG_INFO("Replay export completed: {} ({} packets, {:.1f} s)",
                    finalPath.toStdString(), job.packets.size(), actualSeconds);
        emit exportFinished(job.id, true, QString(), finalPath, job.requestedSeconds,
                            actualSeconds);
    } else {
        DR_LOG_WARN("Replay export failed: {}", error.toStdString());
        emit exportFinished(job.id, false, error, QString(), job.requestedSeconds, actualSeconds);
    }
}

}  // namespace dr
