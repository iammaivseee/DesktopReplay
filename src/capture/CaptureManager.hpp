#pragma once

#include "capture/DxgiCapture.hpp"
#include "capture/AppWindow.hpp"

#include <QObject>
#include <QSize>
#include <QString>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

namespace dr {

enum class CaptureState {
    Stopped,
    Starting,
    Running,
    Recovering,
    Error,
};

struct CaptureStats {
    quint64 frames = 0;
    quint64 metadataOnlyFrames = 0;
    quint64 timeouts = 0;
    quint32 recoveries = 0;
    double fps = 0.0;
    QSize frameSize;
};

// Runs DXGI Desktop Duplication on a dedicated thread and keeps retrying after
// access loss or display changes. Frame callbacks execute on the capture thread;
// the texture is only valid for the duration of the callback, so consumers must
// copy or encode it before returning.
class CaptureManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ isRunning NOTIFY stateChanged)
    Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
    Q_PROPERTY(QString monitorDescription READ monitorDescription NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)

public:
    using FrameCallback = std::function<void(const CaptureFrame&)>;

    explicit CaptureManager(QObject* parent = nullptr);
    ~CaptureManager() override;

    CaptureManager(const CaptureManager&) = delete;
    CaptureManager& operator=(const CaptureManager&) = delete;

    // Must be set before start(); the callback may be replaced while stopped.
    void setFrameCallback(FrameCallback callback);
    // Runs after pacing and before acquiring the next DXGI frame, even
    // when the desktop has become static and there is no new presentation.
    void setBeforeAcquire(std::function<void()> callback) { m_beforeAcquire = std::move(callback); }
    void setFrameRateLimit(int fps) { m_frameRateLimit.store(fps, std::memory_order_relaxed); }

    // Open DXGI on the display adapter before any external encoder selects
    // a different GPU. Start delivering frames only when the consumer is ready.
    using PrepareConsumer = std::function<bool(const MonitorInfo&, ID3D11Device*, QString*)>;
    bool start(const QString& monitorId, QString* error, PrepareConsumer prepare = {});
    bool startWindow(const AppWindow& target, bool cursor, QString* error, PrepareConsumer prepare = {});
    void stop();

    bool isRunning() const;
    CaptureState state() const;
    QString stateText() const;
    QString monitorDescription() const;
    QString lastError() const;
    CaptureStats stats() const;

signals:
    void stateChanged();
    void statsChanged();

private:
    void run(QString monitorId, std::unique_ptr<DxgiCapture> capture);
    void setState(CaptureState state, const QString& error);
    void publishStats(const CaptureStats& stats);

    mutable std::mutex m_mutex;
    CaptureState m_state = CaptureState::Stopped;
    QString m_monitorDescription;
    QString m_lastError;
    CaptureStats m_stats;
    FrameCallback m_callback;
    std::function<void()> m_beforeAcquire;

    std::atomic<int> m_frameRateLimit{0};
    std::atomic<bool> m_stopRequested{false};
    std::thread m_thread;
};

const char* captureStateName(CaptureState state);

}  // namespace dr
