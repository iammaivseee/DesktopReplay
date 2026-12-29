#pragma once

#include <QScreen>
#include "app/ReplayLibrary.hpp"

#include "capture/CaptureManager.hpp"
#include "audio/MicrophoneGain.hpp"
#ifdef DR_HAS_ENCODING
#include "audio/MicrophoneProbe.hpp"
#endif
#include "replay/ReplayFramePipeline.hpp"
#include "presentation/ThemeManager.hpp"
#include "settings/SettingsManager.hpp"

#include <QElapsedTimer>
#include <QDateTime>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

namespace dr {

class GlobalHotkey;
class ReplayEngine;
class ReplayExporter;
struct ReplayExportJob;

// Process-level object that owns configuration, capture and the in-memory
// replay engine. The shell only talks to this object, never to DXGI or FFmpeg.
class Application : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap videoCheck READ videoCheck NOTIFY videoCheckChanged)
    Q_PROPERTY(QObject* library READ library CONSTANT)
    Q_PROPERTY(QVariantMap sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(QStringList windowLabels READ windowLabels NOTIFY windowsChanged)
    Q_PROPERTY(QVariantList gameProfiles READ gameProfiles NOTIFY sourcesChanged)
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString buildType READ buildType CONSTANT)
    Q_PROPERTY(QString settingsPath READ settingsPath CONSTANT)
    Q_PROPERTY(QString logPath READ logPath CONSTANT)
    Q_PROPERTY(int outputFormat READ outputFormat NOTIFY outputFormatChanged)
    Q_PROPERTY(int reserveMiB READ reserveMiB NOTIFY outputDirectoryChanged)
    Q_PROPERTY(QString outputDirectory READ outputDirectory NOTIFY outputDirectoryChanged)
    Q_PROPERTY(QStringList startupWarnings READ startupWarnings NOTIFY startupWarningsChanged)
    Q_PROPERTY(bool captureRunning READ captureRunning NOTIFY captureStateChanged)
    Q_PROPERTY(QString captureState READ captureState NOTIFY captureStateChanged)
    Q_PROPERTY(QString captureMonitor READ captureMonitor NOTIFY captureStateChanged)
    Q_PROPERTY(QString captureError READ captureError NOTIFY captureStateChanged)
    Q_PROPERTY(double captureFps READ captureFps NOTIFY captureStatsChanged)
    Q_PROPERTY(int captureFrameCount READ captureFrameCount NOTIFY captureStatsChanged)
    Q_PROPERTY(QString captureResolution READ captureResolution NOTIFY captureStatsChanged)
    Q_PROPERTY(bool replayActive READ replayActive NOTIFY replayStatsChanged)
    Q_PROPERTY(QString replayEncoder READ replayEncoder NOTIFY replayStatsChanged)
    Q_PROPERTY(QString replayError READ replayError NOTIFY replayStatsChanged)
    Q_PROPERTY(double replayBufferSeconds READ replayBufferSeconds NOTIFY replayStatsChanged)
    Q_PROPERTY(QVariantMap recordingStats READ recordingStats NOTIFY replayStatsChanged)
    Q_PROPERTY(double replayMemoryMiB READ replayMemoryMiB NOTIFY replayStatsChanged)
    Q_PROPERTY(int replayConfiguredSeconds READ replayConfiguredSeconds NOTIFY replayBufferSettingsChanged)
    Q_PROPERTY(int replayMemoryLimitMiB READ replayMemoryLimitMiB NOTIFY replayBufferSettingsChanged)
    Q_PROPERTY(int replayPacketCount READ replayPacketCount NOTIFY replayStatsChanged)
    Q_PROPERTY(int replayGopCount READ replayGopCount NOTIFY replayStatsChanged)
    Q_PROPERTY(int replayEvictedPackets READ replayEvictedPackets NOTIFY replayStatsChanged)
    Q_PROPERTY(int replayPendingExports READ replayPendingExports NOTIFY replayStatsChanged)
    Q_PROPERTY(bool noiseSuppression READ noiseSuppression NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool echoCancellation READ echoCancellation NOTIFY audioSettingsChanged)
    Q_PROPERTY(QString audioWarning READ audioWarning NOTIFY audioWarningChanged)
    Q_PROPERTY(bool microphoneActive READ microphoneActive NOTIFY replayStatsChanged)
    Q_PROPERTY(float microphoneLevel READ microphoneLevel NOTIFY meterChanged)
    Q_PROPERTY(QString micTestState READ micTestState NOTIFY meterChanged)
    Q_PROPERTY(bool micTestAvailable READ micTestAvailable CONSTANT)
    Q_PROPERTY(QString recordingSummary READ recordingSummary NOTIFY replayStatsChanged)
    Q_PROPERTY(QString microphoneDevice READ microphoneDevice NOTIFY replayStatsChanged)
    Q_PROPERTY(QStringList audioInputNames READ audioInputNames NOTIFY audioDevicesChanged)
    Q_PROPERTY(int audioInputIndex READ audioInputIndex NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool mergeAudio READ mergeAudio NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool microphoneEnabled READ microphoneEnabled NOTIFY audioSettingsChanged)
    Q_PROPERTY(int microphoneVolume READ microphoneVolume NOTIFY audioSettingsChanged)
    Q_PROPERTY(int maxMicrophoneVolume READ maxMicrophoneVolume CONSTANT)
    Q_PROPERTY(bool audioActive READ audioActive NOTIFY replayStatsChanged)
    Q_PROPERTY(QString audioDevice READ audioDevice NOTIFY replayStatsChanged)
    Q_PROPERTY(QStringList audioOutputNames READ audioOutputNames NOTIFY audioDevicesChanged)
    Q_PROPERTY(int audioOutputIndex READ audioOutputIndex NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool systemAudioEnabled READ systemAudioEnabled NOTIFY audioSettingsChanged)
    Q_PROPERTY(int audioVolume READ audioVolume NOTIFY audioSettingsChanged)
    Q_PROPERTY(int audioBitrateKbps READ audioBitrateKbps NOTIFY audioSettingsChanged)
    Q_PROPERTY(int videoBitrateMbps READ videoBitrateMbps NOTIFY videoSettingsChanged)
    Q_PROPERTY(int videoProfileIndex READ videoProfileIndex NOTIFY videoSettingsChanged)
    Q_PROPERTY(int videoFps READ videoFps NOTIFY videoSettingsChanged)
    Q_PROPERTY(int videoCodecIndex READ videoCodecIndex NOTIFY videoSettingsChanged)
    Q_PROPERTY(int videoEncoderIndex READ videoEncoderIndex NOTIFY videoSettingsChanged)
    Q_PROPERTY(QStringList videoEncoderNames READ videoEncoderNames CONSTANT)
    Q_PROPERTY(QStringList videoMonitorNames READ videoMonitorNames CONSTANT)
    Q_PROPERTY(QStringList videoMonitorIds READ videoMonitorIds CONSTANT)
    Q_PROPERTY(QStringList videoResolutionNames READ videoResolutionNames CONSTANT)
    Q_PROPERTY(int videoResolutionIndex READ videoResolutionIndex NOTIFY videoSettingsChanged)
    Q_PROPERTY(int videoRateControlIndex READ videoRateControlIndex NOTIFY videoSettingsChanged)
    Q_PROPERTY(int videoMonitorIndex READ videoMonitorIndex NOTIFY videoSettingsChanged)
    Q_PROPERTY(bool notificationsVisualEnabled READ notificationsVisualEnabled CONSTANT)
    Q_PROPERTY(int notificationDurationMs READ notificationDurationMs CONSTANT)
    Q_PROPERTY(QString notificationPosition READ notificationPosition NOTIFY notificationSettingsChanged)
    Q_PROPERTY(QString notificationMessage READ notificationMessage NOTIFY notificationSettingsChanged)
    Q_PROPERTY(bool notificationReplaceDefault READ notificationReplaceDefault NOTIFY notificationSettingsChanged)
    Q_PROPERTY(bool notificationShowDuration READ notificationShowDuration NOTIFY notificationSettingsChanged)
    Q_PROPERTY(bool notificationShowFilename READ notificationShowFilename NOTIFY notificationSettingsChanged)
    Q_PROPERTY(bool notificationShowPath READ notificationShowPath NOTIFY notificationSettingsChanged)
    Q_PROPERTY(bool closeToTray READ closeToTray CONSTANT)
    Q_PROPERTY(bool startMinimized READ startMinimized CONSTANT)
    Q_PROPERTY(double selectiveSaveSeconds READ selectiveSaveSeconds NOTIFY selectiveSaveChanged)
    Q_PROPERTY(bool selectionHasMicrophone READ selectionHasMicrophone NOTIFY selectiveSaveChanged)
    Q_PROPERTY(bool selectionAudioMerged READ selectionAudioMerged NOTIFY selectiveSaveChanged)
    Q_PROPERTY(QList<int> replayPresets READ replayPresets NOTIFY replayPresetsChanged)
    Q_PROPERTY(bool customDurationEnabled READ customDurationEnabled CONSTANT)
    Q_PROPERTY(bool entireBufferEnabled READ entireBufferEnabled CONSTANT)
    Q_PROPERTY(int instantSaveSeconds READ instantSaveSeconds NOTIFY instantSaveSecondsChanged)
    Q_PROPERTY(int lastReplayDuration READ lastReplayDuration NOTIFY lastReplayDurationChanged)
    Q_PROPERTY(bool rememberLastDuration READ rememberLastDuration CONSTANT)
    Q_PROPERTY(QString markerHotkey READ markerHotkey NOTIFY hotkeySettingsChanged)
    Q_PROPERTY(int markedSeconds READ markedSeconds NOTIFY selectiveSaveChanged)
    Q_PROPERTY(QString instantSaveHotkey READ instantSaveHotkey NOTIFY hotkeySettingsChanged)
    Q_PROPERTY(QString selectiveSaveHotkey READ selectiveSaveHotkey NOTIFY hotkeySettingsChanged)
    Q_PROPERTY(QString hotkeyStatus READ hotkeyStatus NOTIFY hotkeySettingsChanged)
    Q_PROPERTY(bool instantHotkeyActive READ instantHotkeyActive NOTIFY hotkeySettingsChanged)
    Q_PROPERTY(bool selectiveHotkeyActive READ selectiveHotkeyActive NOTIFY hotkeySettingsChanged)

public:
    explicit Application(QObject* parent = nullptr);
    explicit Application(SettingsManager settings, QObject* parent = nullptr);
    ~Application() override;

    bool initialize();
    void shutdown();

    QVariantMap videoCheck() const { return m_videoCheck; }
    Q_INVOKABLE void checkVideo(const QString& monitorId);
    Q_INVOKABLE void cancelVideoCheck() { m_videoWorker.request_stop(); }
    ReplayLibrary* library() { return &m_library; }
    ThemeManager* themeManager() { return &m_themeManager; }

    QString language() const { return toString(m_settings.settings().general.language); }
    Q_INVOKABLE bool setLanguage(const QString& language);
    QString version() const;
    QString qtVersion() const;
    QString buildType() const;
    QString settingsPath() const;
    QString logPath() const;
    int outputFormat() const { return m_settings.settings().storage.container == ContainerFormat::Mkv ? 1 : 0; }
    int reserveMiB() const { return m_settings.settings().storage.minFreeSpaceMiB; }
    Q_INVOKABLE bool setReserveMiB(int mib);
    Q_INVOKABLE bool chooseRecordingDirectory();
    bool setRecordingDirectory(const QString& path);
    Q_INVOKABLE bool setOutputFormat(int index);
    QString outputDirectory() const { return m_outputDirectory; }
    QStringList startupWarnings() const { return m_startupWarnings; }

    bool captureRunning() const { return m_capture.isRunning(); }
    QString captureState() const { return m_capture.stateText(); }
    QString captureMonitor() const { return m_capture.monitorDescription(); }
    QString captureError() const { return m_capture.lastError(); }
    double captureFps() const { return m_capture.stats().fps; }
    int captureFrameCount() const { return static_cast<int>(m_capture.stats().frames); }
    QString captureResolution() const;

    QVariantMap sources() const;
    QStringList windowLabels() const;
    QVariantList gameProfiles() const;
    Q_INVOKABLE void refreshWindows();
    Q_INVOKABLE bool applySources(int windowIndex, int audioMode, int audioIndex, int talkKey,
                                  int chatIndex = 0, int chatVolume = 100);
    Q_INVOKABLE bool saveGame(int index, int fps, int bitrate, int profile);
    Q_INVOKABLE bool removeGame(int index);
    bool replayActive() const;
    QVariantMap recordingStats() const;
    void sessionLocked(bool locked);
    Q_INVOKABLE bool setRecordingEnabled(bool enabled);
    QString replayEncoder() const;
    QString replayError() const;
    double replayBufferSeconds() const;
    double replayMemoryMiB() const;
    int replayConfiguredSeconds() const { return m_settings.settings().replayBuffer.maxDurationSeconds; }
    int replayMemoryLimitMiB() const { return m_settings.settings().replayBuffer.memoryLimitMiB; }
    int replayPacketCount() const;
    int replayGopCount() const;
    int replayEvictedPackets() const;
    int replayPendingExports() const;
    float microphoneLevel() const { return m_meter; }
    QString micTestState() const { return m_testState; }
    bool micTestAvailable() const { return !m_audioInputIds.isEmpty(); }
    Q_INVOKABLE void refreshAudioDevices();
    Q_INVOKABLE bool testMicrophone(int index);
    Q_INVOKABLE void endMicrophoneTest();
    QString recordingSummary() const;
    QString diagnosticReport() const;
    Q_INVOKABLE void copyDiagnostics() const;
    bool microphoneActive() const;
    QString audioWarning() const { return m_audioWarning; }
    QString microphoneDevice() const;
    QStringList audioInputNames() const { return m_audioInputNames; }
    int audioInputIndex() const;
    bool mergeAudio() const { return m_settings.settings().audio.mergeAudio; }
    bool microphoneEnabled() const { return m_settings.settings().audio.microphoneEnabled; }
    int microphoneVolume() const { return m_settings.settings().audio.microphoneVolume; }
    int maxMicrophoneVolume() const { return kMaxMicrophoneVolume; }
    bool noiseSuppression() const { return m_settings.settings().audio.noiseSuppression; }
    bool echoCancellation() const { return m_settings.settings().audio.echoCancellation; }
    bool audioActive() const;
    QString audioDevice() const;
    QStringList audioOutputNames() const { return m_audioOutputNames; }
    int audioOutputIndex() const;
    bool systemAudioEnabled() const;
    int audioVolume() const;
    int audioBitrateKbps() const;
    int videoBitrateMbps() const { return m_settings.settings().video.bitrateMbps; }
    int videoProfileIndex() const { return static_cast<int>(performanceProfile(m_settings.settings().video.preset)); }
    int videoFps() const { return m_settings.settings().video.fps; }
    int videoCodecIndex() const { return static_cast<int>(m_settings.settings().video.codec); }
    int videoEncoderIndex() const { return static_cast<int>(m_settings.settings().video.encoder); }
    QStringList videoEncoderNames() const { return {tr("Auto"), tr("NVIDIA NVENC"), tr("AMD AMF"), tr("Intel Quick Sync"), tr("Software")}; }
    QStringList videoMonitorNames() const;
    QStringList videoMonitorIds() const;
    int videoMonitorIndex() const;
    QStringList videoResolutionNames() const { return {tr("Native"), QStringLiteral("1280×720"), QStringLiteral("1920×1080"), QStringLiteral("2560×1440")}; }
    int videoResolutionIndex() const;
    Q_INVOKABLE bool canUseVideoResolution(int resolutionIndex, int monitorIndex) const;
    int videoRateControlIndex() const { return static_cast<int>(m_settings.settings().video.rateControl); }
    bool notificationsVisualEnabled() const;
    int notificationDurationMs() const;
    QString notificationPosition() const;
    QString notificationMessage() const;
    bool notificationReplaceDefault() const;
    bool notificationShowDuration() const;
    bool notificationShowFilename() const;
    bool notificationShowPath() const;
    Q_INVOKABLE bool setNotificationSettings(const QString& position, const QString& message, bool duration, bool filename, bool path, bool replaceDefault);
    Q_INVOKABLE QScreen* recordingScreen() const;
    Q_INVOKABLE void excludeWindowFromCapture(QWindow* window) const;
    bool closeToTray() const;
    bool startMinimized() const;
    QString markerHotkey() const { return m_settings.settings().hotkeys.marker; }
    int markedSeconds() const;
    Q_INVOKABLE void markMoment();
    QString instantSaveHotkey() const { return m_settings.settings().hotkeys.instantSave; }
    QString selectiveSaveHotkey() const { return m_settings.settings().hotkeys.selectiveSave; }
    QString hotkeyStatus() const { return m_hotkeyStatus; }
    bool instantHotkeyActive() const;
    bool selectiveHotkeyActive() const;
    Q_INVOKABLE bool applyHotkeys(const QString& instant, const QString& selective, const QString& marker = QString());

    Q_INVOKABLE void setTheme(const QString& mode);
    Q_INVOKABLE bool saveReplay(double seconds);
    Q_INVOKABLE bool setInstantSaveSeconds(int seconds);
    Q_INVOKABLE void saveInstantReplay();
    Q_INVOKABLE void requestSelectiveSave();
    Q_INVOKABLE bool saveSelectiveReplay(double seconds, bool includeMicrophone);
    Q_INVOKABLE void cancelSelectiveSave();
    double selectiveSaveSeconds() const;
    bool selectionHasMicrophone() const { return m_selectionHasMicrophone; }
    bool selectionAudioMerged() const { return m_selectionAudioMerged; }
    QList<int> replayPresets() const { return m_settings.settings().selectiveSave.presetsSeconds; }
    bool customDurationEnabled() const { return m_settings.settings().selectiveSave.customDurationEnabled; }
    bool entireBufferEnabled() const { return m_settings.settings().selectiveSave.saveEntireBufferEnabled; }
    int instantSaveSeconds() const { return m_settings.settings().instantSave.durationSeconds; }
    int lastReplayDuration() const { return m_settings.settings().selectiveSave.lastDurationSeconds; }
    Q_INVOKABLE int initialReplayDuration() const;
    bool rememberLastDuration() const { return m_settings.settings().selectiveSave.rememberLastDuration; }
    Q_INVOKABLE QString changeReplayPreset(int oldSeconds, int newSeconds);
    Q_PROPERTY(int replayPresetLimit READ replayPresetLimit CONSTANT)
    int replayPresetLimit() const;
    Q_INVOKABLE void toggleReplayBuffer();
    Q_INVOKABLE void openReplayFolder();
    Q_INVOKABLE void playNotificationSound(bool success);

    Q_INVOKABLE void openSettingsFolder();
    Q_INVOKABLE void openLogFolder();
    Q_INVOKABLE void openOutputFolder();
    Q_INVOKABLE bool needsEditorGuide() const { return !m_settings.settings().general.editorGuideSeen; }
    Q_INVOKABLE void dismissEditorGuide();
    Q_INVOKABLE bool setRecordingGain(int percent, bool persist);
    Q_INVOKABLE bool applyAudioSettings(int deviceIndex, bool enabled, int volume, int bitrateKbps,
                                        int inputIndex, bool microphoneEnabled, int microphoneVolume, bool mergeAudio, bool noiseSuppression, bool echoCancellation);
    Q_INVOKABLE bool applyReplayBufferSettings(int durationSeconds, int memoryLimitMiB);
    Q_INVOKABLE bool applyVideoSettings(int fps, int bitrateMbps, int encoderIndex, const QString& monitorId, int resolutionIndex, int rateControlIndex, int codecIndex, int profileIndex);

signals:
    void instantSaveSecondsChanged();
    void languageChanged();
    void notificationSettingsChanged();
    void outputDirectoryChanged();
    void outputFormatChanged();
    void startupWarningsChanged();
    void captureStateChanged();
    void captureStatsChanged();
    void replayStatsChanged();
    void sourcesChanged();
    void windowsChanged();
    void replayBufferSettingsChanged();
    void videoSettingsChanged();
    void videoCheckChanged();
    void audioSettingsChanged();
    void audioDevicesChanged();
    void meterChanged();
    void audioWarningChanged();
    void hotkeySettingsChanged();
    void markerNotice(bool ok);
    // Emitted for every save attempt so the shell can show a toast even when
    // the save fails before any file is created.
    void replaySaveFinished(bool success, const QString& message, const QString& path);
    // Raised by the system-wide hotkey to open the duration chooser in QML.
    void selectiveSaveRequested();
    void selectiveSaveChanged();
    void selectiveSaveClosed();
    void replayPresetsChanged();
    void lastReplayDurationChanged();

#ifdef DR_HAS_ENCODING
protected:
    virtual std::unique_ptr<AudioInput> createProbeInput() const;
#endif

private:
    void persistTheme();
    bool enqueueReplay(ReplayExportJob job, const QDateTime& requestedAt);
    bool registerHotkeys(const HotkeySettings& hotkeys, bool allowFallback);
    void startReplayEngine(const QString& monitorId);
#ifdef DR_HAS_ENCODING
    bool prepareEncoder(const MonitorInfo& monitor, ID3D11Device* device, QString* error);
#endif
    bool restartRecording();

    QList<AppWindow> m_windows;
    AppWindow m_windowTarget, m_audioTarget, m_chatTarget;
    GameProfile m_runningGame;
    DWORD m_gamePid = 0;
    bool resolveSources();
    bool selectGame();
    bool updateGames(const AppSettings& next);
    static unsigned talkVirtualKey(int index);
    SettingsManager m_settings;
    ReplayLibrary m_library;
    QVariantMap m_videoCheck;
    std::jthread m_videoWorker;
    ThemeManager m_themeManager;
    CaptureManager m_capture;
    ReplayEngine* m_replay = nullptr;
    QString m_recordingError;
    QString m_audioWarning;
    void updateAudioWarning();
    ReplayExporter* m_exporter = nullptr;
    GlobalHotkey* m_hotkeys = nullptr;
    ReplayFramePipeline m_pipeline;
    void stopRecording();
    QTimer m_statsTimer, m_meterTimer;
    QElapsedTimer m_testClock;
    float m_meter = 0, m_gameMeter = 0, m_chatMeter = 0;
    QString m_testState;
    void updateMeter();
#ifdef DR_HAS_ENCODING
    std::unique_ptr<MicrophoneProbe> m_probe;
#endif
    QElapsedTimer m_sampleTime;
    quint64 m_previousFrames = 0;
    quint64 m_previousFresh = 0;
    double m_privateMiB = 0;
    double m_encodedFps = 0, m_freshFps = 0;
    bool m_locked = false, m_resumeOnUnlock = false;
    QElapsedTimer m_lastSaveRequest;
    bool m_captureCursor = true;
    QString m_outputDirectory;
    QStringList m_startupWarnings;
    QStringList m_audioInputNames;
    QStringList m_audioInputIds;
    QStringList m_audioOutputNames;
    QStringList m_audioOutputIds;
    QString m_hotkeyStatus;
#ifdef DR_HAS_ENCODING
    std::unique_ptr<ReplayExportJob> m_selection;
#endif
    bool m_selectionHasMicrophone = false;
    bool m_selectionHasSystem = false;
    bool m_selectionAudioMerged = false;
    QDateTime m_selectionTime;
    QTimer m_selectionTimer;
};

}  // namespace dr
