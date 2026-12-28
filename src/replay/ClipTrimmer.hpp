#pragma once
#include <QString>
#include <functional>
#include <stop_token>

namespace dr {
// Times refer to the original clip. The actual start snaps back to a video keyframe.
struct TrimResult {
    bool saved = false;
    qint64 startMs = 0;
    bool outOfSpace = false;
};
TrimResult trimReplay(const QString& input, const QString& output, qint64 fromMs, qint64 toMs,
                      std::stop_token cancel = {}, const std::function<void(int)>& progress = {},
                      quint64 reserve = 0);
}
