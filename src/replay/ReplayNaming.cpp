#include "replay/ReplayNaming.hpp"

#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <cmath>

namespace dr {

QString formatReplayDuration(double seconds)
{
    const int total = std::max(1, static_cast<int>(std::llround(seconds)));
    const int hours = total / 3600;
    const int minutes = (total % 3600) / 60;
    const int remaining = total % 60;

    if (hours > 0) {
        return QStringLiteral("%1h%2m%3s").arg(hours).arg(minutes).arg(remaining);
    }
    if (minutes > 0 && remaining == 0) {
        return QStringLiteral("%1m").arg(minutes);
    }
    if (minutes > 0) {
        return QStringLiteral("%1m%2s").arg(minutes).arg(remaining);
    }
    return QStringLiteral("%1s").arg(remaining);
}

QString replayFileNameBase(const QDateTime& timestamp, double seconds)
{
    return QStringLiteral("Replay_%1_%2")
        .arg(timestamp.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")), formatReplayDuration(seconds));
}

QString uniqueReplayPath(const QString& directory, const QString& baseName, const QString& extension)
{
    const QDir dir(directory);
    QString path = dir.filePath(QStringLiteral("%1.%2").arg(baseName, extension));
    int suffix = 2;
    while (QFileInfo::exists(path) || QFileInfo::exists(path + QStringLiteral(".part"))) {
        path = dir.filePath(QStringLiteral("%1_%2.%3").arg(baseName).arg(suffix++).arg(extension));
    }
    return path;
}

}  // namespace dr
