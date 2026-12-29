#pragma once

#include "replay/ReplayExporter.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStorageInfo>
#include <algorithm>
#include <limits>

namespace dr {
// Packet memory includes metadata, providing a conservative size estimate.
inline quint64 estimatedReplayBytes(const ReplayExportJob& job)
{
    quint64 total = job.reservedBytes;
    const auto add = [&total](const auto& packets) {
        for (const auto& packet : packets) {
            if (!packet) continue;
            const quint64 bytes = packet->memoryBytes;
            total = bytes > std::numeric_limits<quint64>::max() - total
                ? std::numeric_limits<quint64>::max() : total + bytes;
        }
    };
    add(job.packets); add(job.audioPackets); add(job.micPackets); add(job.chatPackets);
    const quint64 overhead = std::max<quint64>(1024 * 1024, (total - job.reservedBytes) / 20);
    return overhead > std::numeric_limits<quint64>::max() - total
        ? std::numeric_limits<quint64>::max() : total + overhead;
}
inline bool insufficientReplaySpace(qint64 available, quint64 required)
{
    return available >= 0 && static_cast<quint64>(available) < required;
}
inline qint64 replayAvailableBytes(const QString& outputDirectory)
{
    QFileInfo path(outputDirectory);
    while (!path.exists()) {
        const QString parent = path.absolutePath();
        if (parent == path.absoluteFilePath()) return -1;
        path.setFile(parent);
    }
    if (!path.isDir()) return -1;
    QStorageInfo storage(path.absoluteFilePath());
    return storage.isValid() && storage.isReady() ? storage.bytesAvailable() : -1;
}
inline QString replayInsufficientSpaceMessage(qint64 available, quint64 required)
{
    constexpr quint64 mib = 1024 * 1024;
    return QCoreApplication::translate("ReplayDiskSpace", "Not enough free disk space to save the replay. Required: approximately %1 MiB; available: %2 MiB. Free up space and try again.")
        .arg(required / mib + (required % mib != 0)).arg(static_cast<quint64>(available) / mib);
}
}
