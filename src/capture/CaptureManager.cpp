#include "capture/CaptureManager.hpp"
#include "capture/FramePacer.hpp"

#include "diagnostics/Logger.hpp"

#include <QElapsedTimer>

#include <chrono>
#include <utility>

namespace dr {
namespace {

bool stopWait(const std::atomic<bool>& flag, int totalMs)
{
    constexpr int stepMs = 100;
    for (int waited = 0; waited < totalMs; waited += stepMs) {
        if (flag.load(std::memory_order_relaxed)) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
    }
    return flag.load(std::memory_order_relaxed);
}

QString describeMonitor(const MonitorInfo& monitor)
{
    return QStringLiteral("%1 — %2×%3 @ %4 Hz")
        .arg(monitor.deviceName)
        .arg(monitor.resolution.width())
        .arg(monitor.resolution.height())
        .arg(monitor.refreshRateHz);
}

}  // namespace

const char* captureStateName(CaptureState state)
{
    switch (state) {
    case CaptureState::Stopped:
        return "Stopped";
    case CaptureState::Starting:
        return "Starting";
    case CaptureState::Running:
        return "Running";
    case CaptureState::Recovering:
        return "Recovering";
    case CaptureState::Error:
        return "Error";
    }
    return "Unknown";
}

CaptureManager::CaptureManager(QObject* parent)
    : QObject(parent)
{
}

CaptureManager::~CaptureManager()
{
    stop();
}

void CaptureManager::setFrameCallback(FrameCallback callback)
{
    std::lock_guard lock(m_mutex);
    m_callback = std::move(callback);
}

bool CaptureManager::start(const QString& monitorId, QString* error, PrepareConsumer prepare)
{
    if (error != nullptr) {
        error->clear();
    }
    if (m_thread.joinable()) {
        if (error != nullptr) {
            *error = QStringLiteral("Capture is already running");
        }
        return false;
    }

    const QList<MonitorInfo> monitors = MonitorManager::enumerate();
    MonitorInfo monitor;
    if (!MonitorManager::resolve(monitorId, monitors, &monitor)) {
        const QString message = QStringLiteral("The selected monitor is not available");
        {
            std::lock_guard lock(m_mutex);
            m_state = CaptureState::Error;
            m_lastError = message;
        }
        emit stateChanged();
        if (error != nullptr) {
            *error = message;
        }
        return false;
    }

    {
        std::lock_guard lock(m_mutex);
        m_state = CaptureState::Starting;
        m_lastError.clear();
        m_stats = CaptureStats{};
        m_monitorDescription = describeMonitor(monitor);
    }
    emit stateChanged();

    QString reason;
    auto capture = DxgiCapture::create(monitor, &reason);
    if (!capture || (prepare && !prepare(monitor, capture->device(), &reason))) {
        setState(CaptureState::Error, reason);
        if (error) *error = reason;
        return false;
    }
    m_stopRequested.store(false, std::memory_order_relaxed);
    m_thread = std::thread(&CaptureManager::run, this, monitorId, std::move(capture));
    return true;
}

void CaptureManager::stop()
{
    m_stopRequested.store(true, std::memory_order_relaxed);
    if (m_thread.joinable() && m_thread.get_id() != std::this_thread::get_id()) {
        m_thread.join();
    }
}

bool CaptureManager::isRunning() const
{
    std::lock_guard lock(m_mutex);
    return m_state == CaptureState::Running || m_state == CaptureState::Starting
        || m_state == CaptureState::Recovering;
}

CaptureState CaptureManager::state() const
{
    std::lock_guard lock(m_mutex);
    return m_state;
}

QString CaptureManager::stateText() const
{
    std::lock_guard lock(m_mutex);
    return QString::fromLatin1(captureStateName(m_state));
}

QString CaptureManager::monitorDescription() const
{
    std::lock_guard lock(m_mutex);
    return m_monitorDescription;
}

QString CaptureManager::lastError() const
{
    std::lock_guard lock(m_mutex);
    return m_lastError;
}

CaptureStats CaptureManager::stats() const
{
    std::lock_guard lock(m_mutex);
    return m_stats;
}

void CaptureManager::setState(CaptureState state, const QString& error)
{
    {
        std::lock_guard lock(m_mutex);
        if (m_state == state && (error.isEmpty() || error == m_lastError)) {
            return;
        }
        m_state = state;
        if (!error.isEmpty() || state == CaptureState::Running) {
            m_lastError = error;
        }
    }
    emit stateChanged();
}

void CaptureManager::publishStats(const CaptureStats& stats)
{
    {
        std::lock_guard lock(m_mutex);
        m_stats = stats;
    }
    emit statsChanged();
}

void CaptureManager::run(QString monitorId, std::unique_ptr<DxgiCapture> capture)
{
    // Keep normal priority. A below-normal thread can starve for seconds on a busy CPU.
    MonitorInfo monitor = capture->monitor();
    QList<MonitorInfo> monitors;
    QString error;
    DR_LOG_INFO("Capture started on {} ({}x{})", monitor.deviceName.toStdString(),
                monitor.resolution.width(), monitor.resolution.height());
    setState(CaptureState::Running, {});

    CaptureStats stats;
    stats.frameSize = capture->frameSize();

    QElapsedTimer statsTimer;
    statsTimer.start();
    quint64 framesSincePublish = 0;

    FramePacer pacer;
    auto nextAcquire = std::chrono::steady_clock::now();
    while (!m_stopRequested.load(std::memory_order_relaxed)) {
        const int fps = m_frameRateLimit.load(std::memory_order_relaxed);
        if (fps > 0) {
            const auto now = std::chrono::steady_clock::now();
            if (nextAcquire > now) pacer.waitUntil(nextAcquire);
            if (m_stopRequested.load(std::memory_order_relaxed)) break;
            const auto period = std::chrono::nanoseconds(1000000000LL / fps);
            const auto wake = std::chrono::steady_clock::now();
            nextAcquire = (wake - nextAcquire >= period ? wake : nextAcquire) + period;
        }
        if (m_beforeAcquire) m_beforeAcquire();
        CaptureFrame frame;
        QString acquireError;
        const CaptureStatus status = capture->acquire(100, frame, &acquireError, false);

        if (status == CaptureStatus::Timeout) {
            ++stats.timeouts;
            // Some drivers serialize AcquireNextFrame with the encoder's
            // immediate context. Yield a small window between blocking calls
            // so an idle frame or keyframe cannot starve on the same device.
            if (fps > 0) pacer.waitUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(1));
        } else if (status == CaptureStatus::Frame) {
            ++stats.frames;
            ++framesSincePublish;
            if (!frame.hasNewImage) {
                ++stats.metadataOnlyFrames;
            }
            stats.frameSize = capture->frameSize();

            FrameCallback callback;
            {
                std::lock_guard lock(m_mutex);
                callback = m_callback;
            }
            if (callback) {
                callback(frame);
            }
            // acquire() releases the previous frame just before requesting the next.
            // Avoid making DXGI copy every desktop update during the pacing wait.
        } else if (status == CaptureStatus::AccessLost || status == CaptureStatus::DeviceLost) {
            setState(CaptureState::Recovering, captureStatusName(status));

            bool recovered = false;
            for (int attempt = 0; attempt < 3 && !m_stopRequested.load(); ++attempt) {
                QString recoverError;
                if (capture->recover(&recoverError)) {
                    recovered = true;
                    break;
                }
                error = recoverError;
                if (stopWait(m_stopRequested, 300)) {
                    break;
                }
            }

            if (!recovered && !m_stopRequested.load()) {
                DR_LOG_WARN("Duplication recovery failed ({}); re-enumerating monitors",
                            error.toStdString());
                monitors = MonitorManager::enumerate();
                MonitorInfo replacement;
                if (MonitorManager::resolve(monitorId, monitors, &replacement)) {
                    QString recreateError;
                    auto recreated = DxgiCapture::create(replacement, &recreateError);
                    if (recreated) {
                        capture = std::move(recreated);
                        monitor = replacement;
                        stats.frameSize = capture->frameSize();
                        recovered = true;
                    } else {
                        error = recreateError;
                    }
                } else {
                    error = QStringLiteral("The selected monitor is no longer available");
                }
            }

            if (recovered) {
                ++stats.recoveries;
                DR_LOG_INFO("Capture recovered on {}", monitor.deviceName.toStdString());
                setState(CaptureState::Running, {});
            } else if (!m_stopRequested.load()) {
                setState(CaptureState::Recovering, error);
                // The desktop or selected monitor can remain unavailable for an
                // arbitrary time (lock screen, sleep, or unplugged display).
                // Release stale DXGI resources and retry until stopped.
                capture.reset();
                while (!m_stopRequested.load()) {
                    if (stopWait(m_stopRequested, 1000)) break;
                    monitors = MonitorManager::enumerate();
                    MonitorInfo replacement;
                    if (!MonitorManager::resolve(monitorId, monitors, &replacement)) continue;
                    QString recreateError;
                    capture = DxgiCapture::create(replacement, &recreateError);
                    if (!capture) continue;
                    monitor = replacement;
                    stats.frameSize = capture->frameSize();
                    ++stats.recoveries;
                    {
                        std::lock_guard lock(m_mutex);
                        m_monitorDescription = describeMonitor(monitor);
                    }
                    setState(CaptureState::Running, {});
                    DR_LOG_INFO("Capture recovered on {}", monitor.deviceName.toStdString());
                    break;
                }
                if (!capture) break;
            }
        } else {
            setState(CaptureState::Error, acquireError);
            break;
        }

        if (statsTimer.elapsed() >= 1000) {
            stats.fps = static_cast<double>(framesSincePublish) * 1000.0
                / static_cast<double>(statsTimer.elapsed());
            publishStats(stats);
            framesSincePublish = 0;
            statsTimer.restart();
        }
    }

    publishStats(stats);
    if (state() != CaptureState::Error) setState(CaptureState::Stopped, {});
    DR_LOG_INFO("Capture stopped on {}", monitor.deviceName.toStdString());
}

}  // namespace dr
