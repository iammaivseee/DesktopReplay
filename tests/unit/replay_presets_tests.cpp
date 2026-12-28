#include "settings/ReplayPresets.hpp"
#include "settings/SettingsManager.hpp"
#include <gtest/gtest.h>
#include <QTemporaryDir>

TEST(ReplayPresets, AddEditDeleteAndKeepShortcutOrder)
{
    dr::SelectiveSaveSettings s;
    s.presetsSeconds.clear();
    using R = dr::PresetResult;
    for (int n : {120, 15, 60, 1800, 1, 5, 6, 8, 9, 10})
        ASSERT_EQ(dr::changeReplayPreset(s, 0, n), R::Ok);
    EXPECT_EQ(dr::changeReplayPreset(s, 0, 11), R::Full);
    EXPECT_EQ(dr::changeReplayPreset(s, 120, 60), R::Duplicate);
    EXPECT_EQ(dr::changeReplayPreset(s, 120, 75), R::Ok);
    EXPECT_EQ(dr::changeReplayPreset(s, 75, 0), R::Ok);
    EXPECT_EQ(dr::changeReplayPreset(s, 75, 0), R::Missing);
    EXPECT_EQ(dr::changeReplayPreset(s, 0, 25), R::Ok);
    EXPECT_EQ(s.presetsSeconds, (QList<int>{15, 60, 1800, 1, 5, 6, 8, 9, 10, 25}));
    s.rememberLastDuration = false;
    EXPECT_EQ(dr::initialReplayDuration(s, 61), 60);
    EXPECT_EQ(dr::initialReplayDuration(s, 0.1), 1);
}

TEST(ReplayPresets, ValidatesRangeAndLastChoice)
{
    dr::SelectiveSaveSettings s;
    s.presetsSeconds = {60};
    for (int n : {0, -2, 1801})
        EXPECT_EQ(dr::changeReplayPreset(s, 0, n), dr::PresetResult::OutOfRange);
    s.customDurationEnabled = s.saveEntireBufferEnabled = false;
    EXPECT_EQ(dr::changeReplayPreset(s, 60, 0), dr::PresetResult::LastRequired);
    s.customDurationEnabled = true;
    EXPECT_EQ(dr::changeReplayPreset(s, 60, 0), dr::PresetResult::Ok);
    EXPECT_TRUE(s.presetsSeconds.isEmpty());
}

TEST(ReplayPresets, LegacyListKeepsFirstTenAndEmptyListStaysEmpty)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    dr::SettingsManager settings(directory.filePath("settings.json"));
    auto config = settings.settings();
    config.selectiveSave.presetsSeconds = {80, 20, 40, 40, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    settings.setSettings(config);
    ASSERT_TRUE(settings.save());
    dr::SettingsManager reloaded(settings.filePath());
    ASSERT_TRUE(reloaded.load());
    EXPECT_EQ(reloaded.settings().selectiveSave.presetsSeconds, (QList<int>{80,20,40,1,2,3,4,5,6,7}));
    config.selectiveSave.presetsSeconds.clear();
    settings.setSettings(config);
    ASSERT_TRUE(settings.save());
    ASSERT_TRUE(reloaded.load());
    EXPECT_TRUE(reloaded.settings().selectiveSave.presetsSeconds.isEmpty());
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
