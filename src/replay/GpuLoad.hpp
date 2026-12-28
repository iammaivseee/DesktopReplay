#pragma once
#include <atomic>
#include <thread>
#include <windows.h>

namespace dr {

// Two high samples to enter, three low ones to leave. Missing counters
// must never leave the recorder throttled indefinitely.
class LoadHysteresis {
public:
    bool update(double percent) {
        if (percent < 0) { *this = {}; return false; }
        const bool transition = m_limited ? percent < 83 : percent >= 94;
        if (!transition) m_streak = 0;
        else if (++m_streak >= (m_limited ? 3 : 2)) {
            m_limited = !m_limited;
            m_streak = 0;
        }
        return m_limited;
    }
private:
    bool m_limited = false;
    int m_streak = 0;
};

class GpuLoad {
public:
    void start(LUID adapter);
    void stop();
    bool limited() const { return m_limited.load(std::memory_order_relaxed); }
    double percent() const { return m_percent.load(std::memory_order_relaxed); }
private:
    std::atomic<bool> m_limited{false};
    std::atomic<double> m_percent{-1};
    std::jthread m_thread;
};
}
