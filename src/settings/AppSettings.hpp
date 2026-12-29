#pragma once

#include "settings/PerformanceProfile.hpp"
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace dr {

inline constexpr int kCurrentSchemaVersion = 2;

enum class ThemeMode { Dark, Light };
enum class Language { System, English, Russian };
enum class ContainerFormat { Mp4, Mkv };
enum class CaptureBackend { Dxgi, Wgc };
enum class VideoCodec { H264, Hevc, Av1 };
enum class EncoderBackend { Auto, Nvenc, Amf, Qsv, Software };
enum class RateControl { Cbr, Vbr, Cqp };
enum class NotificationPosition { TopRight, TopLeft, BottomRight, BottomLeft };

// User-facing string tokens. They are part of the persisted settings schema and
// must stay stable across releases.
QString toString(ThemeMode value);
QString toString(Language value);
QString toString(ContainerFormat value);
QString toString(CaptureBackend value);
QString toString(VideoCodec value);
QString toString(EncoderBackend value);
QString toString(RateControl value);
QString toString(NotificationPosition value);

ThemeMode themeModeFromString(const QString& token, ThemeMode fallback = ThemeMode::Dark);
Language languageFromString(const QString& token, Language fallback = Language::System);
ContainerFormat containerFormatFromString(const QString& token, ContainerFormat fallback = ContainerFormat::Mp4);
CaptureBackend captureBackendFromString(const QString& token, CaptureBackend fallback = CaptureBackend::Dxgi);
VideoCodec videoCodecFromString(const QString& token, VideoCodec fallback = VideoCodec::H264);
EncoderBackend encoderBackendFromString(const QString& token, EncoderBackend fallback = EncoderBackend::Auto);
RateControl rateControlFromString(const QString& token, RateControl fallback = RateControl::Cbr);
NotificationPosition notificationPositionFromString(const QString& token,
                                                    NotificationPosition fallback = NotificationPosition::TopRight);

struct GeneralSettings {
    ThemeMode theme = ThemeMode::Dark;
    Language language = Language::System;
    bool autostart = false;
    bool startMinimized = true;
    bool closeToTray = true;
    bool autoEnableReplayBuffer = true;
    bool editorGuideSeen = false;
};

struct ReplayBufferSettings {
    int maxDurationSeconds = 605;
    int memoryLimitMiB = 2048;
    int gopSeconds = 2;
};

struct HotkeySettings {
    QString instantSave = QStringLiteral("Alt+F10");
    QString selectiveSave = QStringLiteral("Alt+F11");
    QString marker; // opt in, never steal an existing shortcut
};

struct InstantSaveSettings {
    int durationSeconds = 60;
};

struct SelectiveSaveSettings {
    QList<int> presetsSeconds{60, 180, 300, 600};
    bool customDurationEnabled = true;
    bool saveEntireBufferEnabled = true;
    bool freezeTimestampOnHotkey = true;
    int menuTimeoutSeconds = 30;
    bool rememberLastDuration = true;
    int lastDurationSeconds = 60;
    bool requireConfirmation = true;
};

struct VideoSettings {
    CaptureBackend backend = CaptureBackend::Dxgi;
    QString windowPath;
    QString monitorId;  // empty means the primary monitor
    bool nativeResolution = false;
    int width = 1920;
    int height = 1080;
    int fps = 60;
    VideoCodec codec = VideoCodec::H264;
    EncoderBackend encoder = EncoderBackend::Auto;
    RateControl rateControl = RateControl::Cbr;
    int bitrateMbps = 20;
    int maxBitrateMbps = 0;  // 0 means derived from bitrateMbps
    int quality = 23;
    QString preset = QStringLiteral("balanced");
    int keyframeIntervalSeconds = 2;
    bool bFrames = false;
    bool captureCursor = true;
    bool hdr = false;
};

struct AudioSettings {
    bool operator==(const AudioSettings&) const = default;
    bool systemAudioEnabled = true;
    // 0 = endpoint, 1 = include process tree, 2 = exclude process tree.
    int processMode = 0;
    QString processPath, chatPath;
    int chatVolume = 100;
    int talkKeyIndex = 0;
    QString outputDeviceId;  // empty means the system default device
    bool followDefaultDevice = true;
    int systemVolume = 100;
    bool mergeAudio = true;
    bool microphoneEnabled = false;
    QString microphoneDeviceId;
    int microphoneVolume = 100;
    bool noiseSuppression = false;
    bool echoCancellation = false;
    QString codec = QStringLiteral("aac");
    int sampleRate = 48000;
    int channels = 2;
    int bitrateKbps = 192;
};

struct StorageSettings {
    QString outputDirectory;  // empty means Videos/DesktopReplay
    ContainerFormat container = ContainerFormat::Mp4;
    QString filenameTemplate = QStringLiteral("Replay_{date}_{time}_{duration}.{ext}");
    int minFreeSpaceMiB = 1024;
};

struct NotificationSettings {
    bool visualEnabled = true;
    bool soundEnabled = true;
    int durationMs = 3000;
    NotificationPosition position = NotificationPosition::TopRight;
    QString message;  // empty means the default success message
    QString monitorId;  // empty means the captured monitor
    int soundVolume = 50;
    bool replaceDefaultMessage = false;
    bool showDuration = true;
    bool showFileSize = false;
    bool showFilename = false;
    bool showPath = false;
};

struct GameProfile {
    QString path;
    int fps = 60;
    int bitrateMbps = 20;
    QString preset = QStringLiteral("balanced");
    bool operator==(const GameProfile&) const = default;
};

struct AppSettings {
    QList<GameProfile> games;
    GeneralSettings general;
    ReplayBufferSettings replayBuffer;
    HotkeySettings hotkeys;
    InstantSaveSettings instantSave;
    SelectiveSaveSettings selectiveSave;
    VideoSettings video;
    AudioSettings audio;
    StorageSettings storage;
    NotificationSettings notifications;
};

AppSettings defaultSettings();

QJsonObject settingsToJson(const AppSettings& settings);

// Tolerant parser: unknown keys are ignored, wrong types fall back to defaults.
// Value range enforcement is the responsibility of SettingsValidator.
AppSettings settingsFromJson(const QJsonObject& root, QStringList* warnings = nullptr);

}  // namespace dr
