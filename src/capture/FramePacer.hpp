#pragma once

#include <windows.h>
#include <chrono>
#include <thread>

namespace dr {

// Keep capture cadence independent of the system-wide Windows timer period.
// Older systems may reject the high-resolution flag. Fall back without spinning.
class FramePacer {
public:
    using Clock = std::chrono::steady_clock;
    FramePacer() : m_timer(CreateWaitableTimerExW(nullptr, nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE)) {}
    ~FramePacer() { if (m_timer) CloseHandle(m_timer); }
    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;

    void waitUntil(Clock::time_point deadline) const
    {
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - Clock::now()).count();
        if (ns <= 0) return;
        LARGE_INTEGER due{};
        due.QuadPart = -((ns + 99) / 100);
        if (m_timer && SetWaitableTimer(m_timer, &due, 0, nullptr, nullptr, FALSE)
            && WaitForSingleObject(m_timer, DWORD(ns / 1000000 + 50)) == WAIT_OBJECT_0) return;
        std::this_thread::sleep_until(deadline);
    }

private:
    HANDLE m_timer;
};

} // namespace dr
