#include "replay/ReplayExporter.hpp"

#include "diagnostics/Logger.hpp"
#include "replay/ReplayNaming.hpp"
#include "replay/ReplaySelection.hpp"
#include "replay/ReplayDiskSpace.hpp"
#include "replay/SnapshotExporter.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <algorithm>
#include <utility>
#include <unordered_set>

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
    return static_cast<int>(m_queue.size()) + int(m_active != nullptr);
}

quint64 ReplayExporter::pendingRingBytes(const ReplayExportJob& candidate) const
{
    std::lock_guard lock(m_mutex);
    std::unordered_set<const ReplayPacket*> seen;
    quint64 bytes = 0;
    auto count = [&](const ReplayExportJob& job) {
        for (const auto* track : {&job.packets, &job.audioPackets, &job.micPackets, &job.chatPackets}) {
            for (const auto& packet : *track) {
                if (!packet) continue;
                const auto* original = packet->owner ? packet->owner.get() : packet.get();
                // Already evicted data is reflected in available physical memory.
                if (!original->retired.load(std::memory_order_acquire) && seen.insert(original).second)
                    bytes += original->memoryBytes;
            }
        }
    };
    if (m_active) count(*m_active);
    for (const auto& job : m_queue) count(job);
    count(candidate);
    return bytes;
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
            m_active = &job;
        }
        runJob(job);
        std::lock_guard lock(m_mutex);
        m_active = nullptr;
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

    // Each job owns a private staging directory on the destination volume.
    // Never truncate an unrelated .part file or expose an unfinished video.
    QTemporaryDir stage(directory.filePath(".dr-replay-XXXXXX"));
    if (!stage.isValid()) {
        emit exportFinished(job.id, false, tr("Cannot create a temporary file. Check folder permissions and free space."),
                            {}, job.requestedSeconds, actualSeconds);
        return;
    }
    const auto temporaryPath = stage.filePath("replay.part");
    auto finalPath = uniqueReplayPath(job.outputDirectory, job.fileNameBase, job.extension);
    emit exportStarted(job.id, finalPath);

    QString error;
    bool success = exportSnapshot(job.packets, job.streamInfo, job.audioPackets, job.audioInfo,
                                  job.audioStartPts, temporaryPath, job.formatName, &error, job.micPackets, job.chatPackets, job.markers);
    if (success && job.reservedBytes) {
        const auto freeAfterWrite = replayAvailableBytes(job.outputDirectory);
        if (insufficientReplaySpace(freeAfterWrite, job.reservedBytes)) {
            error = replayInsufficientSpaceMessage(freeAfterWrite, job.reservedBytes);
            success = false;
        }
    }
    if (success) {
        // A second writer may have taken the original name while we were muxing.
        finalPath = uniqueReplayPath(job.outputDirectory, job.fileNameBase, job.extension);
        success = QFile::rename(temporaryPath, finalPath);
        if (!success) error = tr("Cannot publish the replay. Check folder permissions and try again.");
    }
    stage.remove();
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
