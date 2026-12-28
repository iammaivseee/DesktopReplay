#pragma once
#include <atomic>
#include <algorithm>
#include <thread>
#include <windows.h>

namespace dr {

// Load levels have separate entry and exit thresholds. Escalate after
// two sustained samples, recover one step at a time after three.
class LoadHysteresis {
public:
    int update(double percent) {
        if (!(percent >= 0)) { *this = {}; return 0; }
        constexpr int exitBelow[] = {0, 80, 87, 94};
        const int requested = percent >= 97 ? 3 : percent >= 92 ? 2 : percent >= 85 ? 1 : 0;
        if (requested > m_level) {
            if (m_pending > m_level) {
                m_level = (std::min)(requested, m_pending);
                m_pending = 0;
            } else m_pending = requested;
            m_recovery = 0;
        } else {
            m_pending = 0;
            if (percent >= exitBelow[m_level]) m_recovery = 0;
            else if (++m_recovery >= 3) { --m_level; m_recovery = 0; }
        }
        return m_level;
    }
    static int fps(int configured, int level, bool congested) {
        const int ceiling = level == 3 ? 20 : level == 2 ? 30 : level == 1 ? 45 : configured;
        const int safe = congested ? (std::max)(1, configured / 2) : configured;
        return (std::min)(ceiling, safe);
    }
private:
    int m_level = 0, m_pending = 0, m_recovery = 0;
};

// Keep the original stream time base. E.g. 60 -> 45 uses 1, 2, 1 ticks.
class TickStride {
public:
    int next(int fps, int target) {
        if (m_previous != target) { m_previous = target; m_remainder = target / 2; }
        m_remainder += fps;
        const int ticks = m_remainder / target;
        m_remainder %= target;
        return ticks;
    }
private:
    int m_previous = 0, m_remainder = 0;
};

class GpuLoad {
public:
    void start(LUID adapter);
    void stop();
    int level() const { return m_level.load(std::memory_order_relaxed); }
    double total() const { return m_total.load(std::memory_order_relaxed); }
    double percent() const { return m_percent.load(std::memory_order_relaxed); }
private:
    std::atomic<int> m_level{0};
    std::atomic<double> m_percent{-1}, m_total{-1};
    std::jthread m_thread;
};
}
