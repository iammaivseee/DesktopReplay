#include <gtest/gtest.h>
#include "capture/AppWindow.hpp"

#include "settings/AppSettings.hpp"
#include "settings/SettingsManager.hpp"
#include "settings/SettingsMigration.hpp"
#include "settings/SettingsValidator.hpp"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>

using namespace dr;

namespace {

TEST(GameSettings, PersistsWindowFilterKeyAndProfile)
{
    auto cfg = defaultSettings();
    cfg.video.backend = CaptureBackend::Wgc;
    cfg.video.windowPath = "C:/Games/Example.exe";
    cfg.audio.talkKeyIndex = 6;
    cfg.audio.processMode = 2;
    cfg.audio.processPath = "C:/App/Music.exe";
    cfg.games.append(GameProfile{cfg.video.windowPath, 45, 28, "adaptive"});
    const auto saved = SettingsValidator::validate(settingsFromJson(settingsToJson(cfg))).settings;
    EXPECT_EQ(saved.video.backend, CaptureBackend::Wgc);
    EXPECT_EQ(saved.video.windowPath, cfg.video.windowPath);
    EXPECT_EQ(saved.audio, cfg.audio);
    EXPECT_EQ(saved.games, cfg.games);
    EXPECT_TRUE(settingsFromJson({}).games.isEmpty());
    EXPECT_EQ(settingsFromJson({}).audio.talkKeyIndex, 0);
}

TEST(GameSettings, ChatRequiresIncludeModeAndIndependentGain)
{
    auto cfg = defaultSettings();
    cfg.audio.processMode = 1;
    cfg.audio.processPath = "C:/Games/App.exe";
    cfg.audio.chatPath = "C:/Chat/App.exe";
    cfg.audio.chatVolume = 45;
    EXPECT_EQ(settingsFromJson(settingsToJson(cfg)).audio, cfg.audio);
    cfg.audio.processMode = 2;
    EXPECT_TRUE(settingsFromJson(settingsToJson(cfg)).audio.chatPath.isEmpty());
    cfg.audio.chatVolume = 180;
    EXPECT_EQ(settingsFromJson(settingsToJson(cfg)).audio.chatVolume, 100);
}

TEST(GameSettings, InvalidFiltersFailClosed)
{
    auto cfg = defaultSettings();
    cfg.audio.microphoneEnabled = true;
    cfg.audio.talkKeyIndex = 111;
    cfg.audio.processMode = -1;
    auto saved = SettingsValidator::validate(cfg).settings;
    EXPECT_FALSE(saved.audio.systemAudioEnabled);
    EXPECT_FALSE(saved.audio.microphoneEnabled);
}

TEST(GameSettings, AmbiguousOrMissingWindowNeverSelectsAnotherDocument)
{
    AppWindow a{reinterpret_cast<HWND>(1), 11, "C:/Game.exe", "One"};
    AppWindow b{reinterpret_cast<HWND>(2), 11, "C:/Game.exe", "Two"};
    EXPECT_EQ(findWindow({a,b}, a.path).handle, nullptr);
    EXPECT_EQ(findWindow({a,b}, a.path, b.handle).handle, b.handle);
    EXPECT_EQ(findWindow({a}, b.path, b.handle).handle, nullptr);
    EXPECT_EQ(findWindow({a}, "C:/game.exe").handle, a.handle);
    EXPECT_EQ(findWindow({a}, "D:/game.exe").handle, nullptr);
}

TEST(PerformanceSettings, ProfilesAnd45FpsSurviveRoundTrip)
{
    for (auto profile : {PerformanceProfile::Economy, PerformanceProfile::Balanced, PerformanceProfile::Adaptive}) {
        auto cfg = defaultSettings();
        cfg.video.fps = 45;
        cfg.video.preset = profileName(profile);
        auto result = SettingsValidator::validate(settingsFromJson(settingsToJson(cfg)));
        EXPECT_EQ(result.settings.video.fps, 45);
        EXPECT_EQ(performanceProfile(result.settings.video.preset), profile);
    }
    auto invalid = defaultSettings();
    invalid.video.preset = "unknown";
    EXPECT_EQ(SettingsValidator::validate(invalid).settings.video.preset, "balanced");
}

void expectSameSettings(const AppSettings& actual, const AppSettings& expected)
{
    EXPECT_EQ(actual.general.theme, expected.general.theme);
    EXPECT_EQ(actual.general.language, expected.general.language);
    EXPECT_EQ(actual.general.autostart, expected.general.autostart);
    EXPECT_EQ(actual.general.startMinimized, expected.general.startMinimized);
    EXPECT_EQ(actual.general.closeToTray, expected.general.closeToTray);
    EXPECT_EQ(actual.general.autoEnableReplayBuffer, expected.general.autoEnableReplayBuffer);

    EXPECT_EQ(actual.replayBuffer.maxDurationSeconds, expected.replayBuffer.maxDurationSeconds);
    EXPECT_EQ(actual.replayBuffer.memoryLimitMiB, expected.replayBuffer.memoryLimitMiB);
    EXPECT_EQ(actual.replayBuffer.gopSeconds, expected.replayBuffer.gopSeconds);

    EXPECT_EQ(actual.hotkeys.instantSave, expected.hotkeys.instantSave);
    EXPECT_EQ(actual.hotkeys.selectiveSave, expected.hotkeys.selectiveSave);

    EXPECT_EQ(actual.instantSave.durationSeconds, expected.instantSave.durationSeconds);
    EXPECT_EQ(actual.selectiveSave.presetsSeconds, expected.selectiveSave.presetsSeconds);
    EXPECT_EQ(actual.selectiveSave.menuTimeoutSeconds, expected.selectiveSave.menuTimeoutSeconds);
    EXPECT_EQ(actual.selectiveSave.requireConfirmation, expected.selectiveSave.requireConfirmation);

    EXPECT_EQ(actual.video.backend, expected.video.backend);
    EXPECT_EQ(actual.video.width, expected.video.width);
    EXPECT_EQ(actual.video.height, expected.video.height);
    EXPECT_EQ(actual.video.fps, expected.video.fps);
    EXPECT_EQ(actual.video.preset, expected.video.preset);
    EXPECT_EQ(actual.video.codec, expected.video.codec);
    EXPECT_EQ(actual.video.encoder, expected.video.encoder);
    EXPECT_EQ(actual.video.bitrateMbps, expected.video.bitrateMbps);
    EXPECT_EQ(actual.video.keyframeIntervalSeconds, expected.video.keyframeIntervalSeconds);
    EXPECT_EQ(actual.video.captureCursor, expected.video.captureCursor);

    EXPECT_EQ(actual.audio.systemAudioEnabled, expected.audio.systemAudioEnabled);
    EXPECT_EQ(actual.audio.sampleRate, expected.audio.sampleRate);
    EXPECT_EQ(actual.audio.bitrateKbps, expected.audio.bitrateKbps);
    EXPECT_EQ(actual.audio.microphoneEnabled, expected.audio.microphoneEnabled);
    EXPECT_EQ(actual.audio.microphoneVolume, expected.audio.microphoneVolume);

    EXPECT_EQ(actual.storage.container, expected.storage.container);
    EXPECT_EQ(actual.storage.minFreeSpaceMiB, expected.storage.minFreeSpaceMiB);

    EXPECT_EQ(actual.notifications.visualEnabled, expected.notifications.visualEnabled);
    EXPECT_EQ(actual.notifications.durationMs, expected.notifications.durationMs);
    EXPECT_EQ(actual.notifications.position, expected.notifications.position);
}

}  // namespace

TEST(AppSettingsTest, DefaultsMatchSpecification)
{
    const AppSettings settings = defaultSettings();

    EXPECT_EQ(settings.general.theme, ThemeMode::Dark);
    EXPECT_TRUE(settings.general.startMinimized);
    EXPECT_TRUE(settings.general.closeToTray);
    EXPECT_FALSE(settings.general.autostart);

    EXPECT_EQ(settings.replayBuffer.maxDurationSeconds, 605);
    EXPECT_EQ(settings.replayBuffer.memoryLimitMiB, 2048);
    EXPECT_EQ(settings.replayBuffer.gopSeconds, 2);

    EXPECT_EQ(settings.hotkeys.instantSave, QStringLiteral("Alt+F10"));
    EXPECT_EQ(settings.hotkeys.selectiveSave, QStringLiteral("Alt+F11"));
    EXPECT_EQ(settings.instantSave.durationSeconds, 60);

    EXPECT_EQ(settings.selectiveSave.presetsSeconds, (QList<int>{60, 180, 300, 600}));
    EXPECT_EQ(settings.selectiveSave.menuTimeoutSeconds, 30);

    EXPECT_EQ(settings.video.backend, CaptureBackend::Dxgi);
    EXPECT_EQ(settings.video.width, 1920);
    EXPECT_EQ(settings.video.height, 1080);
    EXPECT_EQ(settings.video.fps, 60);
    EXPECT_EQ(settings.video.codec, VideoCodec::H264);
    EXPECT_EQ(settings.video.encoder, EncoderBackend::Auto);
    EXPECT_EQ(settings.video.rateControl, RateControl::Cbr);
    EXPECT_EQ(settings.video.bitrateMbps, 20);
    EXPECT_TRUE(settings.video.captureCursor);

    EXPECT_TRUE(settings.audio.systemAudioEnabled);
    EXPECT_FALSE(settings.audio.microphoneEnabled);
    EXPECT_EQ(settings.audio.microphoneVolume, 100);
    EXPECT_EQ(settings.audio.sampleRate, 48000);
    EXPECT_EQ(settings.audio.bitrateKbps, 192);

    EXPECT_EQ(settings.storage.container, ContainerFormat::Mp4);
    EXPECT_EQ(settings.storage.minFreeSpaceMiB, 1024);

    EXPECT_TRUE(settings.notifications.visualEnabled);
    EXPECT_TRUE(settings.notifications.soundEnabled);
    EXPECT_EQ(settings.notifications.durationMs, 3000);
    EXPECT_EQ(settings.notifications.position, NotificationPosition::TopRight);
    EXPECT_FALSE(settings.notifications.showFileSize);
    EXPECT_FALSE(settings.notifications.showFilename);
}

TEST(AppSettingsTest, UpgradeFrom100PreservesRecordingPreferencesAcrossRestart)
{
    // Schema and string values from v1.0.0. Use a disposable profile only.
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString path = tmp.filePath("settings.json");
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    const QByteArray legacy = R"({
        "schemaVersion": 2,
        "general": {"language":"russian"},
        "storage": {"outputDirectory":"D:/Clips/Gameplay"},
        "selectiveSave": {"presetsSeconds":[15,30,90,120,300]},
        "hotkeys": {"instantSave":"Ctrl+F8","selectiveSave":"Ctrl+F9"},
        "audio": {"outputDeviceId":"pinned-output","followDefaultDevice":false,
                  "microphoneEnabled":true,"microphoneDeviceId":"pinned-mic",
                  "microphoneVolume":155,"mergeAudio":false}
    })";
    ASSERT_EQ(file.write(legacy),legacy.size());
    file.close();
    for (int launch=0; launch<2; ++launch) {
        SettingsManager manager(path);
        ASSERT_TRUE(manager.load());
        const auto& config = manager.settings();
        EXPECT_EQ(config.general.language,Language::Russian);
        EXPECT_EQ(config.storage.outputDirectory,"D:/Clips/Gameplay");
        EXPECT_EQ(config.selectiveSave.presetsSeconds,(QList<int>{15,30,90,120,300}));
        EXPECT_EQ(config.hotkeys.instantSave,"Ctrl+F8");
        EXPECT_EQ(config.hotkeys.selectiveSave,"Ctrl+F9");
        EXPECT_FALSE(config.audio.followDefaultDevice);
        EXPECT_EQ(config.audio.outputDeviceId,"pinned-output");
        EXPECT_TRUE(config.audio.microphoneEnabled);
        EXPECT_EQ(config.audio.microphoneDeviceId,"pinned-mic");
        EXPECT_EQ(config.audio.microphoneVolume,155);
        EXPECT_FALSE(config.audio.mergeAudio);
        ASSERT_TRUE(manager.save());
    }
}

TEST(AppSettingsTest, JsonRoundTripPreservesValues)
{
    AppSettings origin = defaultSettings();
    origin.general.theme = ThemeMode::Light;
    origin.general.language = Language::Russian;
    origin.selectiveSave.presetsSeconds = {30, 90, 240};
    origin.video.codec = VideoCodec::Hevc;
    origin.video.encoder = EncoderBackend::Nvenc;
    origin.video.bitrateMbps = 35;
    origin.audio.microphoneEnabled = true;
    origin.audio.microphoneVolume = 155;
    origin.audio.noiseSuppression = true;
    origin.audio.echoCancellation = true;
    origin.storage.container = ContainerFormat::Mkv;
    origin.notifications.position = NotificationPosition::BottomLeft;
    origin.notifications.showFilename = true;

    const QJsonObject json = settingsToJson(origin);
    EXPECT_EQ(SettingsMigration::schemaVersionOf(json), kCurrentSchemaVersion);

    const AppSettings restored = settingsFromJson(json);
    expectSameSettings(restored, origin);
    EXPECT_TRUE(restored.audio.noiseSuppression);
    EXPECT_TRUE(restored.audio.echoCancellation);
}

TEST(AppSettingsTest, InvalidValuesFallBackToDefaults)
{
    QJsonObject root;
    QJsonObject video;
    video.insert(QStringLiteral("codec"), QStringLiteral("vp9"));
    video.insert(QStringLiteral("fps"), 120);
    video.insert(QStringLiteral("bitrateMbps"), QStringLiteral("fast"));
    video.insert(QStringLiteral("captureCursor"), QStringLiteral("yes"));
    root.insert(QStringLiteral("video"), video);

    const AppSettings parsed = settingsFromJson(root);
    EXPECT_EQ(parsed.video.codec, VideoCodec::H264);
    EXPECT_EQ(parsed.video.bitrateMbps, 20);
    EXPECT_TRUE(parsed.video.captureCursor);

    // Frame rate is syntactically valid but unsupported; the validator is the
    // component that snaps it to a supported value.
    EXPECT_EQ(parsed.video.fps, 120);
    const auto validated = SettingsValidator::validate(parsed);
    EXPECT_EQ(validated.settings.video.fps, 60);
}

TEST(SettingsValidatorTest, ClampsOutOfRangeValues)
{
    AppSettings input = defaultSettings();
    input.replayBuffer.maxDurationSeconds = 99999;
    input.replayBuffer.memoryLimitMiB = 10;
    input.video.fps = 31;
    input.video.bitrateMbps = 500;
    input.notifications.durationMs = 100;
    input.notifications.soundVolume = 150;
    input.audio.microphoneVolume = 230;
    input.audio.systemVolume = 200;

    const auto result = SettingsValidator::validate(input);

    EXPECT_TRUE(result.changed);
    EXPECT_EQ(result.settings.replayBuffer.maxDurationSeconds, 1800);
    EXPECT_EQ(result.settings.replayBuffer.memoryLimitMiB, 128);
    EXPECT_EQ(result.settings.video.fps, 30);
    EXPECT_EQ(result.settings.video.bitrateMbps, 200);
    EXPECT_EQ(result.settings.notifications.durationMs, 1000);
    EXPECT_EQ(result.settings.notifications.soundVolume, 100);
    EXPECT_EQ(result.settings.audio.microphoneVolume, 200);
    EXPECT_EQ(result.settings.audio.systemVolume, 100);
    EXPECT_FALSE(result.warnings.isEmpty());
}

TEST(SettingsValidatorTest, DuplicateHotkeysAreRejected)
{
    AppSettings input = defaultSettings();
    input.hotkeys.selectiveSave = input.hotkeys.instantSave;

    const auto result = SettingsValidator::validate(input);
    EXPECT_NE(result.settings.hotkeys.instantSave, result.settings.hotkeys.selectiveSave);
}

TEST(SettingsValidatorTest, MemoryEstimateMatchesSpecificationExample)
{
    // 20 Mbit/s video + 192 kbit/s audio over ten minutes is ~1514 MiB.
    const double estimate = SettingsValidator::estimateBufferMemoryMiB(600, 20, 192);
    EXPECT_NEAR(estimate, 1514.4, 0.1);
}

TEST(SettingsMigrationTest, AddsSchemaVersionToLegacyDocument)
{
    QStringList notes;
    const QJsonObject migrated = SettingsMigration::migrate(QJsonObject{}, &notes);
    EXPECT_EQ(SettingsMigration::schemaVersionOf(migrated), kCurrentSchemaVersion);
    EXPECT_FALSE(notes.isEmpty());
}

TEST(SettingsMigrationTest, KeepsKnownValuesOfLegacyDocument)
{
    QJsonObject legacy;
    QJsonObject general;
    general.insert(QStringLiteral("theme"), QStringLiteral("light"));
    legacy.insert(QStringLiteral("general"), general);

    const QJsonObject migrated = SettingsMigration::migrate(legacy);
    const AppSettings parsed = settingsFromJson(migrated);
    EXPECT_EQ(parsed.general.theme, ThemeMode::Light);
}

TEST(SettingsMigrationTest, UpgradesLegacyHotkeysAndBufferLimit)
{
    QJsonObject legacy;
    legacy.insert(QStringLiteral("schemaVersion"), 1);
    QJsonObject hotkeys;
    hotkeys.insert(QStringLiteral("instantSave"), QStringLiteral("Alt+F9"));
    hotkeys.insert(QStringLiteral("selectiveSave"), QStringLiteral("Alt+F10"));
    legacy.insert(QStringLiteral("hotkeys"), hotkeys);
    QJsonObject buffer;
    buffer.insert(QStringLiteral("maxDurationSeconds"), 600);
    legacy.insert(QStringLiteral("replayBuffer"), buffer);

    const QJsonObject migrated = SettingsMigration::migrate(legacy);
    const AppSettings parsed = settingsFromJson(migrated);
    EXPECT_EQ(parsed.hotkeys.instantSave, QStringLiteral("Alt+F10"));
    EXPECT_EQ(parsed.hotkeys.selectiveSave, QStringLiteral("Alt+F11"));
    EXPECT_EQ(parsed.replayBuffer.maxDurationSeconds, 605);
}

class SettingsManagerTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(m_temp.isValid()); }

    QString filePath() const { return QDir(m_temp.path()).filePath(QStringLiteral("settings.json")); }

    QTemporaryDir m_temp;
};

TEST_F(SettingsManagerTest, CreatesDefaultFileOnFirstLoad)
{
    SettingsManager manager(filePath());
    ASSERT_TRUE(manager.load());
    EXPECT_TRUE(QFile::exists(filePath()));

    SettingsManager reloaded(filePath());
    ASSERT_TRUE(reloaded.load());
    expectSameSettings(reloaded.settings(), defaultSettings());
}

TEST_F(SettingsManagerTest, PersistsChanges)
{
    SettingsManager manager(filePath());
    ASSERT_TRUE(manager.load());

    AppSettings changed = manager.settings();
    changed.general.theme = ThemeMode::Light;
    changed.video.bitrateMbps = 35;
    changed.audio.microphoneVolume = 200;
    manager.setSettings(changed);
    ASSERT_TRUE(manager.save());

    SettingsManager reloaded(filePath());
    ASSERT_TRUE(reloaded.load());
    EXPECT_EQ(reloaded.settings().general.theme, ThemeMode::Light);
    EXPECT_EQ(reloaded.settings().video.bitrateMbps, 35);
    EXPECT_EQ(reloaded.settings().audio.microphoneVolume, 200);
}

TEST_F(SettingsManagerTest, RecoversFromDamagedFile)
{
    {
        QFile file(filePath());
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("{ this is not json");
    }

    SettingsManager manager(filePath());
    ASSERT_TRUE(manager.load());
    EXPECT_EQ(manager.settings().general.theme, ThemeMode::Dark);

    const QStringList entries = QDir(m_temp.path()).entryList(QStringList{QStringLiteral("settings.json.corrupt-*")});
    EXPECT_FALSE(entries.isEmpty());
    EXPECT_TRUE(QFile::exists(filePath()));

    bool sawDamageWarning = false;
    for (const QString& warning : manager.warnings()) {
        if (warning.contains(QStringLiteral("damaged"), Qt::CaseInsensitive)) {
            sawDamageWarning = true;
        }
    }
    EXPECT_TRUE(sawDamageWarning);
}

TEST_F(SettingsManagerTest, RepairsOutOfRangeValuesOnLoad)
{
    QJsonObject root = settingsToJson(defaultSettings());
    QJsonObject video = root.value(QStringLiteral("video")).toObject();
    video.insert(QStringLiteral("fps"), 31);
    root.insert(QStringLiteral("video"), video);

    {
        QFile file(filePath());
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(root).toJson());
    }

    SettingsManager manager(filePath());
    ASSERT_TRUE(manager.load());
    EXPECT_EQ(manager.settings().video.fps, 30);
    EXPECT_FALSE(manager.warnings().isEmpty());
}
