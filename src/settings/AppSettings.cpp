#include "settings/AppSettings.hpp"

#include <QJsonArray>

#include <array>
#include <utility>

namespace dr {
namespace {

template <typename Enum, std::size_t N>
QString tokenFor(Enum value, const std::array<std::pair<Enum, const char*>, N>& table)
{
    for (const auto& [candidate, token] : table) {
        if (candidate == value) {
            return QString::fromLatin1(token);
        }
    }
    return {};
}

template <typename Enum, std::size_t N>
Enum valueFor(const QString& token, const std::array<std::pair<Enum, const char*>, N>& table, Enum fallback)
{
    for (const auto& [candidate, name] : table) {
        if (token.compare(QString::fromLatin1(name), Qt::CaseInsensitive) == 0) {
            return candidate;
        }
    }
    return fallback;
}

constexpr std::array kThemeTokens{
    std::pair{ThemeMode::Dark, "dark"},
    std::pair{ThemeMode::Light, "light"},
};

constexpr std::array kLanguageTokens{
    std::pair{Language::System, "system"},
    std::pair{Language::English, "english"},
    std::pair{Language::Russian, "russian"},
};

constexpr std::array kContainerTokens{
    std::pair{ContainerFormat::Mp4, "mp4"},
    std::pair{ContainerFormat::Mkv, "mkv"},
};

constexpr std::array kCaptureBackendTokens{
    std::pair{CaptureBackend::Dxgi, "dxgi"},
    std::pair{CaptureBackend::Wgc, "wgc"},
};

constexpr std::array kVideoCodecTokens{
    std::pair{VideoCodec::H264, "h264"},
    std::pair{VideoCodec::Hevc, "hevc"},
    std::pair{VideoCodec::Av1, "av1"},
};

constexpr std::array kEncoderTokens{
    std::pair{EncoderBackend::Auto, "auto"},
    std::pair{EncoderBackend::Nvenc, "nvenc"},
    std::pair{EncoderBackend::Amf, "amf"},
    std::pair{EncoderBackend::Qsv, "qsv"},
    std::pair{EncoderBackend::Software, "software"},
};

constexpr std::array kRateControlTokens{
    std::pair{RateControl::Cbr, "cbr"},
    std::pair{RateControl::Vbr, "vbr"},
    std::pair{RateControl::Cqp, "cqp"},
};

constexpr std::array kNotificationPositionTokens{
    std::pair{NotificationPosition::TopRight, "topRight"},
    std::pair{NotificationPosition::TopLeft, "topLeft"},
    std::pair{NotificationPosition::BottomRight, "bottomRight"},
    std::pair{NotificationPosition::BottomLeft, "bottomLeft"},
};

template <typename Enum, std::size_t N>
Enum readEnum(const QJsonObject& object, QLatin1StringView key, const std::array<std::pair<Enum, const char*>, N>& table,
              Enum fallback)
{
    const QJsonValue value = object.value(key);
    if (value.isUndefined()) {
        return fallback;
    }
    if (!value.isString()) {
        return fallback;
    }
    return valueFor(value.toString(), table, fallback);
}

QString readString(const QJsonObject& object, QLatin1StringView key, const QString& fallback)
{
    const QJsonValue value = object.value(key);
    return value.isString() ? value.toString() : fallback;
}

bool readBool(const QJsonObject& object, QLatin1StringView key, bool fallback)
{
    const QJsonValue value = object.value(key);
    return value.isBool() ? value.toBool() : fallback;
}

int readInt(const QJsonObject& object, QLatin1StringView key, int fallback)
{
    const QJsonValue value = object.value(key);
    if (value.isDouble()) {
        return static_cast<int>(value.toDouble());
    }
    return fallback;
}

QList<int> readIntList(const QJsonObject& object, QLatin1StringView key, const QList<int>& fallback)
{
    const QJsonValue value = object.value(key);
    if (!value.isArray()) {
        return fallback;
    }
    QList<int> result;
    const QJsonArray array = value.toArray();
    result.reserve(array.size());
    for (const QJsonValue& entry : array) {
        if (!entry.isDouble()) {
            return fallback;
        }
        result.append(static_cast<int>(entry.toDouble()));
    }
    return result;
}

QJsonObject readObject(const QJsonObject& root, QLatin1StringView key)
{
    const QJsonValue value = root.value(key);
    return value.isObject() ? value.toObject() : QJsonObject{};
}

QJsonArray toJsonArray(const QList<int>& values)
{
    QJsonArray array;
    for (const int value : values) {
        array.append(value);
    }
    return array;
}

}  // namespace

QString toString(ThemeMode value)
{
    return tokenFor(value, kThemeTokens);
}

QString toString(Language value)
{
    return tokenFor(value, kLanguageTokens);
}

QString toString(ContainerFormat value)
{
    return tokenFor(value, kContainerTokens);
}

QString toString(CaptureBackend value)
{
    return tokenFor(value, kCaptureBackendTokens);
}

QString toString(VideoCodec value)
{
    return tokenFor(value, kVideoCodecTokens);
}

QString toString(EncoderBackend value)
{
    return tokenFor(value, kEncoderTokens);
}

QString toString(RateControl value)
{
    return tokenFor(value, kRateControlTokens);
}

QString toString(NotificationPosition value)
{
    return tokenFor(value, kNotificationPositionTokens);
}

ThemeMode themeModeFromString(const QString& token, ThemeMode fallback)
{
    return valueFor(token, kThemeTokens, fallback);
}

Language languageFromString(const QString& token, Language fallback)
{
    return valueFor(token, kLanguageTokens, fallback);
}

ContainerFormat containerFormatFromString(const QString& token, ContainerFormat fallback)
{
    return valueFor(token, kContainerTokens, fallback);
}

CaptureBackend captureBackendFromString(const QString& token, CaptureBackend fallback)
{
    return valueFor(token, kCaptureBackendTokens, fallback);
}

VideoCodec videoCodecFromString(const QString& token, VideoCodec fallback)
{
    return valueFor(token, kVideoCodecTokens, fallback);
}

EncoderBackend encoderBackendFromString(const QString& token, EncoderBackend fallback)
{
    return valueFor(token, kEncoderTokens, fallback);
}

RateControl rateControlFromString(const QString& token, RateControl fallback)
{
    return valueFor(token, kRateControlTokens, fallback);
}

NotificationPosition notificationPositionFromString(const QString& token, NotificationPosition fallback)
{
    return valueFor(token, kNotificationPositionTokens, fallback);
}

AppSettings defaultSettings()
{
    return AppSettings{};
}

QJsonObject settingsToJson(const AppSettings& settings)
{
    QJsonObject root;
    root.insert(QStringLiteral("schemaVersion"), kCurrentSchemaVersion);

    QJsonObject general;
    general.insert(QStringLiteral("theme"), toString(settings.general.theme));
    general.insert(QStringLiteral("language"), toString(settings.general.language));
    general.insert(QStringLiteral("autostart"), settings.general.autostart);
    general.insert(QStringLiteral("startMinimized"), settings.general.startMinimized);
    general.insert(QStringLiteral("closeToTray"), settings.general.closeToTray);
    general.insert(QStringLiteral("autoEnableReplayBuffer"), settings.general.autoEnableReplayBuffer);
    general.insert(QStringLiteral("editorGuideSeen"), settings.general.editorGuideSeen);
    root.insert(QStringLiteral("general"), general);

    QJsonObject replayBuffer;
    replayBuffer.insert(QStringLiteral("maxDurationSeconds"), settings.replayBuffer.maxDurationSeconds);
    replayBuffer.insert(QStringLiteral("memoryLimitMiB"), settings.replayBuffer.memoryLimitMiB);
    replayBuffer.insert(QStringLiteral("gopSeconds"), settings.replayBuffer.gopSeconds);
    root.insert(QStringLiteral("replayBuffer"), replayBuffer);

    QJsonObject hotkeys;
    hotkeys.insert("marker", settings.hotkeys.marker);
    hotkeys.insert(QStringLiteral("instantSave"), settings.hotkeys.instantSave);
    hotkeys.insert(QStringLiteral("selectiveSave"), settings.hotkeys.selectiveSave);
    root.insert(QStringLiteral("hotkeys"), hotkeys);

    QJsonObject instantSave;
    instantSave.insert(QStringLiteral("durationSeconds"), settings.instantSave.durationSeconds);
    root.insert(QStringLiteral("instantSave"), instantSave);

    QJsonObject selectiveSave;
    selectiveSave.insert(QStringLiteral("presetsSeconds"), toJsonArray(settings.selectiveSave.presetsSeconds));
    selectiveSave.insert(QStringLiteral("customDurationEnabled"), settings.selectiveSave.customDurationEnabled);
    selectiveSave.insert(QStringLiteral("saveEntireBufferEnabled"), settings.selectiveSave.saveEntireBufferEnabled);
    selectiveSave.insert(QStringLiteral("freezeTimestampOnHotkey"), settings.selectiveSave.freezeTimestampOnHotkey);
    selectiveSave.insert(QStringLiteral("menuTimeoutSeconds"), settings.selectiveSave.menuTimeoutSeconds);
    selectiveSave.insert(QStringLiteral("rememberLastDuration"), settings.selectiveSave.rememberLastDuration);
    selectiveSave.insert(QStringLiteral("lastDurationSeconds"), settings.selectiveSave.lastDurationSeconds);
    selectiveSave.insert(QStringLiteral("requireConfirmation"), settings.selectiveSave.requireConfirmation);
    root.insert(QStringLiteral("selectiveSave"), selectiveSave);

    QJsonObject video;
    QJsonArray games;
    for (const auto& game : settings.games) {
        games.append(QJsonObject{{"path", game.path}, {"fps", game.fps},
                                 {"bitrateMbps", game.bitrateMbps}, {"preset", game.preset}});
    }
    root.insert("games", games);
    video.insert("windowPath", settings.video.windowPath);
    video.insert(QStringLiteral("backend"), toString(settings.video.backend));
    video.insert(QStringLiteral("monitorId"), settings.video.monitorId);
    video.insert(QStringLiteral("nativeResolution"), settings.video.nativeResolution);
    video.insert(QStringLiteral("width"), settings.video.width);
    video.insert(QStringLiteral("height"), settings.video.height);
    video.insert(QStringLiteral("fps"), settings.video.fps);
    video.insert(QStringLiteral("codec"), toString(settings.video.codec));
    video.insert(QStringLiteral("encoder"), toString(settings.video.encoder));
    video.insert(QStringLiteral("rateControl"), toString(settings.video.rateControl));
    video.insert(QStringLiteral("bitrateMbps"), settings.video.bitrateMbps);
    video.insert(QStringLiteral("maxBitrateMbps"), settings.video.maxBitrateMbps);
    video.insert(QStringLiteral("quality"), settings.video.quality);
    video.insert(QStringLiteral("preset"), settings.video.preset);
    video.insert(QStringLiteral("keyframeIntervalSeconds"), settings.video.keyframeIntervalSeconds);
    video.insert(QStringLiteral("bFrames"), settings.video.bFrames);
    video.insert(QStringLiteral("captureCursor"), settings.video.captureCursor);
    video.insert(QStringLiteral("hdr"), settings.video.hdr);
    root.insert(QStringLiteral("video"), video);

    QJsonObject audio;
    audio.insert(QStringLiteral("systemAudioEnabled"), settings.audio.systemAudioEnabled);
    audio.insert("processMode", settings.audio.processMode);
    audio.insert("processPath", settings.audio.processPath);
    audio.insert("chatPath", settings.audio.chatPath);
    audio.insert("chatVolume", settings.audio.chatVolume);
    audio.insert("talkKeyIndex", settings.audio.talkKeyIndex);
    audio.insert(QStringLiteral("outputDeviceId"), settings.audio.outputDeviceId);
    audio.insert(QStringLiteral("followDefaultDevice"), settings.audio.followDefaultDevice);
    audio.insert(QStringLiteral("systemVolume"), settings.audio.systemVolume);
    audio.insert(QStringLiteral("mergeAudio"), settings.audio.mergeAudio);
    audio.insert(QStringLiteral("microphoneEnabled"), settings.audio.microphoneEnabled);
    audio.insert(QStringLiteral("microphoneDeviceId"), settings.audio.microphoneDeviceId);
    audio.insert(QStringLiteral("microphoneVolume"), settings.audio.microphoneVolume);
    audio.insert(QStringLiteral("noiseSuppression"), settings.audio.noiseSuppression);
    audio.insert(QStringLiteral("echoCancellation"), settings.audio.echoCancellation);
    audio.insert(QStringLiteral("codec"), settings.audio.codec);
    audio.insert(QStringLiteral("sampleRate"), settings.audio.sampleRate);
    audio.insert(QStringLiteral("channels"), settings.audio.channels);
    audio.insert(QStringLiteral("bitrateKbps"), settings.audio.bitrateKbps);
    root.insert(QStringLiteral("audio"), audio);

    QJsonObject storage;
    storage.insert(QStringLiteral("outputDirectory"), settings.storage.outputDirectory);
    storage.insert(QStringLiteral("container"), toString(settings.storage.container));
    storage.insert(QStringLiteral("filenameTemplate"), settings.storage.filenameTemplate);
    storage.insert(QStringLiteral("minFreeSpaceMiB"), settings.storage.minFreeSpaceMiB);
    root.insert(QStringLiteral("storage"), storage);

    QJsonObject notifications;
    notifications.insert(QStringLiteral("visualEnabled"), settings.notifications.visualEnabled);
    notifications.insert(QStringLiteral("soundEnabled"), settings.notifications.soundEnabled);
    notifications.insert(QStringLiteral("durationMs"), settings.notifications.durationMs);
    notifications.insert(QStringLiteral("position"), toString(settings.notifications.position));
    notifications.insert(QStringLiteral("message"), settings.notifications.message);
    notifications.insert(QStringLiteral("replaceDefaultMessage"), settings.notifications.replaceDefaultMessage);
    notifications.insert(QStringLiteral("monitorId"), settings.notifications.monitorId);
    notifications.insert(QStringLiteral("soundVolume"), settings.notifications.soundVolume);
    notifications.insert(QStringLiteral("showDuration"), settings.notifications.showDuration);
    notifications.insert(QStringLiteral("showFileSize"), settings.notifications.showFileSize);
    notifications.insert(QStringLiteral("showFilename"), settings.notifications.showFilename);
    notifications.insert(QStringLiteral("showPath"), settings.notifications.showPath);
    root.insert(QStringLiteral("notifications"), notifications);

    return root;
}

AppSettings settingsFromJson(const QJsonObject& root, QStringList* warnings)
{
    AppSettings settings = defaultSettings();
    Q_UNUSED(warnings)

    const QJsonObject general = readObject(root, QLatin1StringView("general"));
    settings.general.theme = readEnum(general, QLatin1StringView("theme"), kThemeTokens, settings.general.theme);
    settings.general.language =
        readEnum(general, QLatin1StringView("language"), kLanguageTokens, settings.general.language);
    settings.general.autostart = readBool(general, QLatin1StringView("autostart"), settings.general.autostart);
    settings.general.startMinimized =
        readBool(general, QLatin1StringView("startMinimized"), settings.general.startMinimized);
    settings.general.closeToTray =
        readBool(general, QLatin1StringView("closeToTray"), settings.general.closeToTray);
    settings.general.editorGuideSeen = readBool(general, QLatin1StringView("editorGuideSeen"), false);
    settings.general.autoEnableReplayBuffer = readBool(general, QLatin1StringView("autoEnableReplayBuffer"),
                                                      settings.general.autoEnableReplayBuffer);

    const QJsonObject replayBuffer = readObject(root, QLatin1StringView("replayBuffer"));
    settings.replayBuffer.maxDurationSeconds =
        readInt(replayBuffer, QLatin1StringView("maxDurationSeconds"), settings.replayBuffer.maxDurationSeconds);
    settings.replayBuffer.memoryLimitMiB =
        readInt(replayBuffer, QLatin1StringView("memoryLimitMiB"), settings.replayBuffer.memoryLimitMiB);
    settings.replayBuffer.gopSeconds =
        readInt(replayBuffer, QLatin1StringView("gopSeconds"), settings.replayBuffer.gopSeconds);

    const QJsonObject hotkeys = readObject(root, QLatin1StringView("hotkeys"));
    settings.hotkeys.marker = hotkeys.value("marker").toString();
    settings.hotkeys.instantSave = readString(hotkeys, QLatin1StringView("instantSave"), settings.hotkeys.instantSave);
    settings.hotkeys.selectiveSave =
        readString(hotkeys, QLatin1StringView("selectiveSave"), settings.hotkeys.selectiveSave);

    const QJsonObject instantSave = readObject(root, QLatin1StringView("instantSave"));
    settings.instantSave.durationSeconds =
        readInt(instantSave, QLatin1StringView("durationSeconds"), settings.instantSave.durationSeconds);

    const QJsonObject selectiveSave = readObject(root, QLatin1StringView("selectiveSave"));
    settings.selectiveSave.presetsSeconds =
        readIntList(selectiveSave, QLatin1StringView("presetsSeconds"), settings.selectiveSave.presetsSeconds);
    settings.selectiveSave.customDurationEnabled = readBool(
        selectiveSave, QLatin1StringView("customDurationEnabled"), settings.selectiveSave.customDurationEnabled);
    settings.selectiveSave.saveEntireBufferEnabled = readBool(
        selectiveSave, QLatin1StringView("saveEntireBufferEnabled"), settings.selectiveSave.saveEntireBufferEnabled);
    settings.selectiveSave.freezeTimestampOnHotkey = readBool(
        selectiveSave, QLatin1StringView("freezeTimestampOnHotkey"), settings.selectiveSave.freezeTimestampOnHotkey);
    settings.selectiveSave.menuTimeoutSeconds = readInt(
        selectiveSave, QLatin1StringView("menuTimeoutSeconds"), settings.selectiveSave.menuTimeoutSeconds);
    settings.selectiveSave.rememberLastDuration = readBool(
        selectiveSave, QLatin1StringView("rememberLastDuration"), settings.selectiveSave.rememberLastDuration);
    settings.selectiveSave.lastDurationSeconds = readInt(
        selectiveSave, QLatin1StringView("lastDurationSeconds"), settings.selectiveSave.lastDurationSeconds);
    settings.selectiveSave.requireConfirmation = readBool(
        selectiveSave, QLatin1StringView("requireConfirmation"), settings.selectiveSave.requireConfirmation);

    const QJsonObject video = readObject(root, QLatin1StringView("video"));
    for (const auto& item : root.value("games").toArray()) {
        const auto game = item.toObject();
        const auto path = game.value("path").toString();
        if (path.isEmpty() || settings.games.size() >= 128) continue;
        const int fps = game.value("fps").toInt();
        const auto preset = profileName(performanceProfile(game.value("preset").toString()));
        settings.games.append(GameProfile{path, fps == 30 || fps == 45 ? fps : 60,
            qBound(1, game.value("bitrateMbps").toInt(20), 200), preset});
    }
    settings.video.windowPath = video.value("windowPath").toString();
    settings.video.backend =
        readEnum(video, QLatin1StringView("backend"), kCaptureBackendTokens, settings.video.backend);
    settings.video.monitorId = readString(video, QLatin1StringView("monitorId"), settings.video.monitorId);
    settings.video.nativeResolution =
        readBool(video, QLatin1StringView("nativeResolution"), settings.video.nativeResolution);
    settings.video.width = readInt(video, QLatin1StringView("width"), settings.video.width);
    settings.video.height = readInt(video, QLatin1StringView("height"), settings.video.height);
    settings.video.fps = readInt(video, QLatin1StringView("fps"), settings.video.fps);
    settings.video.codec = readEnum(video, QLatin1StringView("codec"), kVideoCodecTokens, settings.video.codec);
    settings.video.encoder =
        readEnum(video, QLatin1StringView("encoder"), kEncoderTokens, settings.video.encoder);
    settings.video.rateControl =
        readEnum(video, QLatin1StringView("rateControl"), kRateControlTokens, settings.video.rateControl);
    settings.video.bitrateMbps = readInt(video, QLatin1StringView("bitrateMbps"), settings.video.bitrateMbps);
    settings.video.maxBitrateMbps =
        readInt(video, QLatin1StringView("maxBitrateMbps"), settings.video.maxBitrateMbps);
    settings.video.quality = readInt(video, QLatin1StringView("quality"), settings.video.quality);
    settings.video.preset = readString(video, QLatin1StringView("preset"), settings.video.preset);
    settings.video.keyframeIntervalSeconds = readInt(video, QLatin1StringView("keyframeIntervalSeconds"),
                                                     settings.video.keyframeIntervalSeconds);
    settings.video.bFrames = readBool(video, QLatin1StringView("bFrames"), settings.video.bFrames);
    settings.video.captureCursor =
        readBool(video, QLatin1StringView("captureCursor"), settings.video.captureCursor);
    settings.video.hdr = readBool(video, QLatin1StringView("hdr"), settings.video.hdr);

    const QJsonObject audio = readObject(root, QLatin1StringView("audio"));
    settings.audio.systemAudioEnabled =
        readBool(audio, QLatin1StringView("systemAudioEnabled"), settings.audio.systemAudioEnabled);
    settings.audio.processMode = audio.value("processMode").toInt();
    settings.audio.processPath = audio.value("processPath").toString();
    if (settings.audio.processMode == 1) settings.audio.chatPath = audio.value("chatPath").toString();
    settings.audio.chatVolume = qBound(0, audio.value("chatVolume").toInt(100), 100);
    settings.audio.talkKeyIndex = audio.value("talkKeyIndex").toInt();
    settings.audio.outputDeviceId = readString(audio, QLatin1StringView("outputDeviceId"), settings.audio.outputDeviceId);
    settings.audio.followDefaultDevice =
        readBool(audio, QLatin1StringView("followDefaultDevice"), settings.audio.followDefaultDevice);
    settings.audio.systemVolume = readInt(audio, QLatin1StringView("systemVolume"), settings.audio.systemVolume);
    settings.audio.mergeAudio = readBool(audio, QLatin1StringView("mergeAudio"), settings.audio.mergeAudio);
    settings.audio.microphoneEnabled =
        readBool(audio, QLatin1StringView("microphoneEnabled"), settings.audio.microphoneEnabled);
    settings.audio.microphoneDeviceId =
        readString(audio, QLatin1StringView("microphoneDeviceId"), settings.audio.microphoneDeviceId);
    settings.audio.noiseSuppression = readBool(audio, QLatin1StringView("noiseSuppression"), false);
    settings.audio.echoCancellation = readBool(audio, QLatin1StringView("echoCancellation"), false);
    settings.audio.microphoneVolume =
        readInt(audio, QLatin1StringView("microphoneVolume"), settings.audio.microphoneVolume);
    settings.audio.codec = readString(audio, QLatin1StringView("codec"), settings.audio.codec);
    settings.audio.sampleRate = readInt(audio, QLatin1StringView("sampleRate"), settings.audio.sampleRate);
    settings.audio.channels = readInt(audio, QLatin1StringView("channels"), settings.audio.channels);
    settings.audio.bitrateKbps = readInt(audio, QLatin1StringView("bitrateKbps"), settings.audio.bitrateKbps);

    const QJsonObject storage = readObject(root, QLatin1StringView("storage"));
    settings.storage.outputDirectory =
        readString(storage, QLatin1StringView("outputDirectory"), settings.storage.outputDirectory);
    settings.storage.container =
        readEnum(storage, QLatin1StringView("container"), kContainerTokens, settings.storage.container);
    settings.storage.filenameTemplate =
        readString(storage, QLatin1StringView("filenameTemplate"), settings.storage.filenameTemplate);
    settings.storage.minFreeSpaceMiB =
        readInt(storage, QLatin1StringView("minFreeSpaceMiB"), settings.storage.minFreeSpaceMiB);

    const QJsonObject notifications = readObject(root, QLatin1StringView("notifications"));
    settings.notifications.visualEnabled =
        readBool(notifications, QLatin1StringView("visualEnabled"), settings.notifications.visualEnabled);
    settings.notifications.soundEnabled =
        readBool(notifications, QLatin1StringView("soundEnabled"), settings.notifications.soundEnabled);
    settings.notifications.durationMs =
        readInt(notifications, QLatin1StringView("durationMs"), settings.notifications.durationMs);
    settings.notifications.position = readEnum(notifications, QLatin1StringView("position"),
                                               kNotificationPositionTokens, settings.notifications.position);
    settings.notifications.message = readString(notifications, QLatin1StringView("message"), settings.notifications.message).left(120);
    settings.notifications.replaceDefaultMessage = readBool(notifications, QLatin1StringView("replaceDefaultMessage"), false);
    settings.notifications.monitorId =
        readString(notifications, QLatin1StringView("monitorId"), settings.notifications.monitorId);
    settings.notifications.soundVolume =
        readInt(notifications, QLatin1StringView("soundVolume"), settings.notifications.soundVolume);
    settings.notifications.showDuration =
        readBool(notifications, QLatin1StringView("showDuration"), settings.notifications.showDuration);
    settings.notifications.showFileSize =
        readBool(notifications, QLatin1StringView("showFileSize"), settings.notifications.showFileSize);
    settings.notifications.showFilename =
        readBool(notifications, QLatin1StringView("showFilename"), settings.notifications.showFilename);
    settings.notifications.showPath = readBool(notifications, QLatin1StringView("showPath"), settings.notifications.showPath);

    return settings;
}

}  // namespace dr
