#pragma once
#include "audio/WasapiLoopback.hpp"
#include <algorithm>
#include <chrono>
#include <future>
#include <memory>
#include <utility>

namespace dr {

// Owned and polled by the recorder's control thread. The mixer keeps its
// original clock and tracks while an endpoint is being reopened.
class RecoveringInput {
public:
    explicit RecoveringInput(std::unique_ptr<AudioInput> input) : m_input(std::move(input)) {}
    ~RecoveringInput() { stop(); }

    bool start(const AudioCaptureConfig& config, std::function<int64_t()> clock,
               AudioDataCallback callback, QString* error)
    {
        m_config = config;
        m_clock = std::move(clock);
        m_callback = std::move(callback);
        const bool opened = m_input->start(m_config, m_clock, m_callback, error);
        // Keep the intended endpoint and track layout when a USB device
        // is missing at startup. A process ID is never safe to retry.
        m_started = opened || !m_config.processId;
        return opened;
    }

    bool isRunning() const
    {
        // WASAPI sets its running flag before activation completes.
        return m_started && !m_open.valid() && m_input->isRunning();
    }
    QString deviceName() const { return m_input->deviceName(); }

    // True exactly once per successful reconnection. Never resolve a process
    // filter again by PID, which Windows may already have reused.
    bool poll(qint64 nowMs)
    {
        if (!m_started || m_config.processId) return false;
        if (m_open.valid()) {
            if (m_open.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
                return false;
            if (m_open.get() && m_input->isRunning()) {
                m_due = -1;
                m_delay = 2000;
                return true;
            }
            m_delay = std::min(m_delay * 2, 30000);
            m_due = nowMs + m_delay;
            return false;
        }
        if (m_input->isRunning()) return false;
        if (m_due < 0) m_due = nowMs + m_delay;
        if (nowMs < m_due) return false;
        try {
            m_open = std::async(std::launch::async, [this] {
                try {
                    m_input->stop();
                    QString error;
                    return m_input->start(m_config, m_clock, m_callback, &error);
                } catch (const std::exception&) {
                    return false;
                }
            });
        } catch (const std::system_error&) {
            m_due = nowMs + 30000;
        }
        return false;
    }

    void stop()
    {
        if (m_open.valid()) m_open.wait();
        if (m_started) m_input->stop();
        m_started = false;
    }

private:
    std::unique_ptr<AudioInput> m_input;
    AudioCaptureConfig m_config;
    std::function<int64_t()> m_clock;
    AudioDataCallback m_callback;
    std::future<bool> m_open;
    bool m_started = false;
    qint64 m_due = -1;
    int m_delay = 2000;
};

} // namespace dr
