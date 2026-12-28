#include "replay/GpuLoad.hpp"
#include "diagnostics/Logger.hpp"
#include <pdh.h>
#include <pdhmsg.h>
#include <algorithm>
#include <condition_variable>
#include <map>
#include <vector>
#include <cwchar>

namespace dr {
namespace {
struct Query {
    PDH_HQUERY handle = nullptr;
    ~Query() { if (handle) PdhCloseQuery(handle); }
};

double sample(PDH_HCOUNTER counter, LUID adapter, std::vector<PDH_FMT_COUNTERVALUE_ITEM_W>& items)
{
    DWORD bytes = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA
        || !bytes || bytes > 16 * 1024 * 1024) return -1;
    items.resize((bytes + sizeof(items[0]) - 1) / sizeof(items[0]));
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items.data()) != ERROR_SUCCESS)
        return -1;
    // Sum processes sharing one physical engine, never different engines.
    std::map<std::pair<unsigned, unsigned>, double> totals;
    double peak = -1;
    for (DWORD i = 0; i < count; ++i) {
        const auto& item = items[i];
        if (item.FmtValue.CStatus > PDH_CSTATUS_NEW_DATA || !item.szName
            || !std::wcsstr(item.szName, L"engtype_3D")) continue;
        unsigned pid, high, low, physical, engine;
        if (swscanf_s(item.szName, L"pid_%u_luid_%x_%x_phys_%u_eng_%u",
                      &pid, &high, &low, &physical, &engine) != 5
            || high != static_cast<unsigned>(adapter.HighPart) || low != adapter.LowPart) continue;
        auto& total = totals[{physical, engine}];
        if (pid != GetCurrentProcessId()) total += item.FmtValue.doubleValue;
        peak = std::max(peak, total);
    }
    return std::min(100.0, peak);
}
}

void GpuLoad::start(LUID adapter)
{
    stop();
    m_thread = std::jthread([this, adapter](std::stop_token token) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        Query query;
        PDH_HCOUNTER counter = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &query.handle) != ERROR_SUCCESS
            || PdhAddEnglishCounterW(query.handle, LR"(\GPU Engine(*)\Utilization Percentage)",
                                     0, &counter) != ERROR_SUCCESS) {
            DR_LOG_WARN("GPU counters unavailable, using capture pressure only");
            return;
        }
        PdhCollectQueryData(query.handle);
        std::mutex mutex;
        std::unique_lock lock(mutex);
        std::condition_variable_any wake;
        std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> items;
        LoadHysteresis state;
        while (!token.stop_requested()) {
            wake.wait_for(lock, token, std::chrono::seconds(1), [] { return false; });
            if (token.stop_requested()) break;
            const double load = PdhCollectQueryData(query.handle) == ERROR_SUCCESS
                ? sample(counter, adapter, items) : -1;
            m_percent.store(load, std::memory_order_relaxed);
            const bool limit = state.update(load);
            if (m_limited.exchange(limit) != limit)
                DR_LOG_INFO("GPU pressure limit {}, external 3D load {:.1f}%", limit, load);
        }
    });
}

void GpuLoad::stop()
{
    m_thread = {};
    m_limited = false;
    m_percent = -1;
}
}
