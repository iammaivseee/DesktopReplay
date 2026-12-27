#include "replay/ReplayNaming.hpp"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTime>

#include <gtest/gtest.h>

namespace {

QDateTime fixedTimestamp()
{
    return QDateTime(QDate(2026, 12, 10), QTime(18, 30, 0));
}

}  // namespace

TEST(ReplayNamingTest, FormatsHumanDurationTokens)
{
    EXPECT_EQ(dr::formatReplayDuration(0.2), QStringLiteral("1s"));
    EXPECT_EQ(dr::formatReplayDuration(10.3), QStringLiteral("10s"));
    EXPECT_EQ(dr::formatReplayDuration(60.0), QStringLiteral("1m"));
    EXPECT_EQ(dr::formatReplayDuration(90.0), QStringLiteral("1m30s"));
    EXPECT_EQ(dr::formatReplayDuration(455.0), QStringLiteral("7m35s"));
    EXPECT_EQ(dr::formatReplayDuration(600.0), QStringLiteral("10m"));
    EXPECT_EQ(dr::formatReplayDuration(3600.0), QStringLiteral("1h0m0s"));
    EXPECT_EQ(dr::formatReplayDuration(7384.0), QStringLiteral("2h3m4s"));
}

TEST(ReplayNamingTest, BuildsReplayFileNameBase)
{
    EXPECT_EQ(dr::replayFileNameBase(fixedTimestamp(), 60.0),
              QStringLiteral("Replay_2026-12-10_18-30-00_1m"));
    EXPECT_EQ(dr::replayFileNameBase(fixedTimestamp(), 10.3),
              QStringLiteral("Replay_2026-12-10_18-30-00_10s"));
}

TEST(ReplayNamingTest, AddsSuffixInsteadOfOverwriting)
{
    QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const QString base = QStringLiteral("Replay_2026-12-10_18-30-00_10s");

    const QString first = dr::uniqueReplayPath(temp.path(), base, QStringLiteral("mp4"));
    EXPECT_EQ(first, QDir(temp.path()).filePath(base + QStringLiteral(".mp4")));

    ASSERT_TRUE(QFile(first).open(QIODevice::WriteOnly));
    QFile(first).close();

    const QString second = dr::uniqueReplayPath(temp.path(), base, QStringLiteral("mp4"));
    EXPECT_EQ(second, QDir(temp.path()).filePath(base + QStringLiteral("_2.mp4")));

    ASSERT_TRUE(QFile(second).open(QIODevice::WriteOnly));
    QFile(second).close();

    const QString third = dr::uniqueReplayPath(temp.path(), base, QStringLiteral("mp4"));
    EXPECT_EQ(third, QDir(temp.path()).filePath(base + QStringLiteral("_3.mp4")));
}

TEST(ReplayNamingTest, KeepsRequestedExtension)
{
    QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const QString path =
        dr::uniqueReplayPath(temp.path(), QStringLiteral("Replay_clip"), QStringLiteral("mkv"));
    EXPECT_TRUE(path.endsWith(QStringLiteral("Replay_clip.mkv")));
}

TEST(ReplayNamingTest, PreservesUnfinishedExport)
{
    QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    QFile part(temp.filePath("Replay_clip.mp4.part"));
    ASSERT_TRUE(part.open(QIODevice::WriteOnly));
    part.close();
    EXPECT_EQ(dr::uniqueReplayPath(temp.path(), "Replay_clip", "mp4"),
              temp.filePath("Replay_clip_2.mp4"));
}
