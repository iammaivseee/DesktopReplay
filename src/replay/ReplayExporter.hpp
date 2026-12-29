#pragma once

#include "encode/AudioEncoder.hpp"
#include "encode/VideoEncoder.hpp"
#include "replay/ReplayBuffer.hpp"

#include <QObject>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace dr {

// One frozen replay range waiting to be remuxed. The packet references keep
// the data alive even after the ring buffer evicts it.
struct ReplayExportJob {
    quint64 id = 0;
    std::vector<int> markers; // milliseconds relative to the actual first frame
    std::vector<ReplayPacketPtr> packets;
    VideoStreamInfo streamInfo;
    std::vector<ReplayPacketPtr> audioPackets;
    std::vector<ReplayPacketPtr> micPackets, chatPackets;
    AudioStreamInfo audioInfo;
    int64_t audioStartPts = 0;
    QString outputDirectory;
    quint64 reservedBytes = 0;
    QString fileNameBase;  // Replay_2026-12-10_18-30-00_1m
    QString extension;     // mp4 / mkv
    QString formatName;    // mp4 / matroska
    double requestedSeconds = 0.0;
};

// Serialises exports on a background thread so capture and the UI keep
// running. Files are staged in a private directory and renamed only after the
// container trailer is complete.
class ReplayExporter : public QObject {
    Q_OBJECT

public:
    explicit ReplayExporter(QObject* parent = nullptr);
    ~ReplayExporter() override;

    // Returns the job id, or 0 when the bounded queue is full or the exporter
    // is shutting down.
    quint64 enqueue(ReplayExportJob job);
    int pendingJobs() const;
    // Worst-case extra data if the live ring rolls over before these saves finish.
    quint64 pendingRingBytes(const ReplayExportJob& candidate) const;

    // Finishes the current job and any queued exports, then joins the worker.
    void shutdown();

signals:
    void exportStarted(quint64 id, const QString& path);
    void exportFinished(quint64 id, bool success, const QString& error, const QString& path,
                        double requestedSeconds, double actualSeconds);

private:
    void workerLoop();
    void runJob(const ReplayExportJob& job);

    static constexpr std::size_t kMaxQueued = 4;

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<ReplayExportJob> m_queue;
    quint64 m_nextId = 1;
    bool m_shutdown = false;
    const ReplayExportJob* m_active = nullptr; // worker stack, protected by m_mutex

    std::thread m_thread;
};

}  // namespace dr
