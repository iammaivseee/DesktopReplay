#include "settings/ReplayPresets.hpp"
#include "settings/SettingsManager.hpp"
#include <gtest/gtest.h>
#include <QTemporaryDir>

TEST(ReplayPresets, SortsDeduplicatesAndPersists)
{
    QList<int> presets;
    QString error;
    ASSERT_TRUE(dr::parseReplayPresets("120, 15, 60, 15, 1800", &presets, &error));
    EXPECT_EQ(presets, (QList<int>{15, 60, 120, 1800}));
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    dr::SettingsManager settings(directory.filePath("settings.json"));
    auto config = settings.settings();
    config.selectiveSave.presetsSeconds = presets;
    settings.setSettings(config);
    ASSERT_TRUE(settings.save());
    dr::SettingsManager reloaded(settings.filePath());
    ASSERT_TRUE(reloaded.load());
    EXPECT_EQ(reloaded.settings().selectiveSave.presetsSeconds, presets);
}

TEST(ReplayPresets, RejectsMalformedAndOutOfRangeWithoutChangingValues)
{
    for (const auto* input : {"", "15,", "0,60", "1801", "1.5", "-2", "abc", "1,,2",
                              "1,2,3,4,5,6,7,8,9,10,11,12,13"}) {
        QList<int> values{60};
        QString error;
        EXPECT_FALSE(dr::parseReplayPresets(input, &values, &error)) << input;
        EXPECT_EQ(values, (QList<int>{60}));
        EXPECT_FALSE(error.isEmpty());
    }
}

TEST(ReplayPresets, RestoresCustomDurationEvenWhenBufferIsShorter)
{
    dr::SelectiveSaveSettings settings;
    settings.lastDurationSeconds = 75;
    EXPECT_EQ(dr::initialReplayDuration(settings, 10), 75);
    settings.customDurationEnabled = false;
    EXPECT_EQ(dr::initialReplayDuration(settings, 200), 180);
    settings.lastDurationSeconds = 300;
    EXPECT_EQ(dr::initialReplayDuration(settings, 10), 300);
    settings.rememberLastDuration = false;
    EXPECT_EQ(dr::initialReplayDuration(settings, 200), 180);
}

TEST(ReplayPresets, RememberedDurationSurvivesRestart)
{
    QTemporaryDir directory;
    dr::SettingsManager settings(directory.filePath("settings.json"));
    auto config = settings.settings();
    config.selectiveSave.lastDurationSeconds = 75;
    settings.setSettings(config);
    ASSERT_TRUE(settings.save());
    dr::SettingsManager reopened(settings.filePath());
    ASSERT_TRUE(reopened.load());
    EXPECT_EQ(dr::initialReplayDuration(reopened.settings().selectiveSave, 10), 75);
}
