#pragma once

#include <QDateTime>
#include <QString>

namespace dr {

// "10s", "1m", "7m35s", "1h2m3s". Sub-second remains are rounded to the
// nearest second with a minimum of one, because the file name must describe
// the clip that was actually written.
QString formatReplayDuration(double seconds);

// Replay_2026-12-10_18-30-00_1m
QString replayFileNameBase(const QDateTime& timestamp, double seconds);

// Adds _2, _3, ... until the path does not exist. The caller is responsible
// for the directory existing.
QString uniqueReplayPath(const QString& directory, const QString& baseName, const QString& extension);

}  // namespace dr
