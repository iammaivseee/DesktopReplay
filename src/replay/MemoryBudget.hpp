#pragma once
#include <algorithm>
#include <cstddef>

namespace dr {
// Sampled every two seconds. A temporary cap never overwrites user settings.
class MemoryBudget {
public:
    size_t configure(size_t bytes) {
        if (m_current == m_maximum || !bytes) m_current = bytes;
        m_maximum = bytes;
        return m_current = (std::min)(m_current, bytes);
    }

    size_t sample(size_t availableMiB, size_t totalMiB, size_t usedBytes) {
        if (!m_maximum || !totalMiB) return m_current;
        constexpr size_t mib = 1024 * 1024;
        const auto reserve = std::clamp<size_t>(totalMiB / 12, 512, 1536);
        const auto floor = (std::min)(m_maximum, 128 * mib);
        if (availableMiB < reserve) {
            m_good = 0;
            if (++m_low >= 2) {
                const auto used = (std::min)(m_current, usedBytes);
                m_current = (std::max)(floor, used - (std::min)(used / 4, 128 * mib));
                m_low = 0;
            }
        } else {
            m_low = 0;
            if (availableMiB < reserve + 512 || m_current == m_maximum) m_good = 0;
            else if (++m_good >= 3) {
                m_current = (std::min)(m_maximum, m_current + 64 * mib);
                m_good = 0;
            }
        }
        return m_current;
    }
private:
    size_t m_maximum = 0, m_current = 0;
    int m_good = 0, m_low = 0;
};
}
