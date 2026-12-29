#include "app/Application.hpp"

#include "app/GlobalHotkey.hpp"
#include "settings/ReplayPresets.hpp"
#include "capture/MonitorManager.hpp"
#include "diagnostics/Logger.hpp"
#ifdef DR_HAS_ENCODING
#include "audio/AudioDeviceManager.hpp"
#include "replay/ReplayEngine.hpp"
#include "replay/ReplayExporter.hpp"
#include "replay/ReplayDiskSpace.hpp"
#include "replay/ReplayNaming.hpp"
#include "replay/ReplaySelection.hpp"
#endif

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QTemporaryFile>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QScreen>
#include <QWindow>
#include <QUrl>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <cmath>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace dr {

Application::Application(QObject* parent)
    : Application(SettingsManager(SettingsManager::defaultFilePath()), parent)
{
}

Application::Application(SettingsManager settings, QObject* parent)
    : QObject(parent)
    , m_settings(std::move(settings))
{
    m_outputDirectory = m_settings.settings().storage.outputDirectory;
    m_library.setDirectory(m_outputDirectory);
    m_library.setReserve(reserveMiB());
    connect(&m_capture, &CaptureManager::stateChanged, this, &Application::captureStateChanged);
    connect(&m_capture, &CaptureManager::statsChanged, this, &Application::captureStatsChanged);

    m_selectionTimer.setSingleShot(true);
    connect(&m_selectionTimer, &QTimer::timeout, this, &Application::cancelSelectiveSave);
#ifdef DR_HAS_ENCODING
    m_audioInputNames = {tr("System default")};
    m_audioInputIds = {QString()};
#endif
    m_meterTimer.setInterval(80);
    connect(&m_meterTimer, &QTimer::timeout, this, &Application::updateMeter);
    m_statsTimer.setInterval(500);
    connect(&m_statsTimer, &QTimer::timeout, this, [this] {
#ifdef DR_HAS_ENCODING
        // Stop the surviving worker (and WASAPI) after a terminal error.
        // Recovering DXGI sessions still count as running.
        if (m_replay && !replayActive()) {
            m_recordingError = m_replay->lastError();
            if (m_recordingError.isEmpty()) m_recordingError = m_capture.lastError();
            stopRecording();
        }
        if (m_replay) {
            m_replay->pollAudioInputs();
            m_gameMeter = m_replay->gameLevel();
            m_chatMeter = m_replay->chatLevel();
            m_library.setCapturePressure(m_replay->captureFps()<m_replay->configuredFps());
            if (!m_meterTimer.isActive()) updateMeter();
            updateAudioWarning();
        }
        if (m_replay && m_sampleTime.isValid() && m_sampleTime.elapsed() >= 1900) {
            if (m_settings.settings().audio.processMode && m_settings.settings().audio.chatPath.isEmpty() && m_settings.settings().audio.systemAudioEnabled
                && (!m_replay->audioActive() || processFile(m_audioTarget.pid).compare(m_audioTarget.path, Qt::CaseInsensitive))) {
                m_recordingError = tr("Application audio ended. Select the source again.");
                stopRecording();
                emit replayStatsChanged();
                return;
            }
            if (selectGame()) {
                restartRecording();
                emit replayStatsChanged();
                return;
            }
            const auto count = m_replay->encodedFrames();
            const auto fresh = m_replay->freshFrames();
            const auto interval = m_sampleTime.restart();
            m_freshFps = (fresh-m_previousFresh)*1000.0/interval;
            m_previousFresh = fresh;
            m_encodedFps = (count - m_previousFrames) * 1000.0 / interval;
            m_previousFrames = count;
            PROCESS_MEMORY_COUNTERS_EX usage{};
            if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&usage), sizeof(usage)))
                m_privateMiB = usage.PrivateUsage / 1048576.0;
            MEMORYSTATUSEX memory{};
            memory.dwLength = sizeof(memory);
            if (GlobalMemoryStatusEx(&memory))
                m_replay->updateAvailableMemory(memory.ullAvailPhys >> 20, memory.ullTotalPhys >> 20);
        }
#endif
        emit replayStatsChanged();
    });
}

Application::~Application()
{
    cancelVideoCheck();
    if (m_videoWorker.joinable()) m_videoWorker.join();
    stopRecording();
}

void Application::refreshAudioDevices()
{
#ifdef DR_HAS_ENCODING
    m_audioInputNames = {tr("System default")};
    m_audioInputIds = {QString()};
    for (const auto& device : enumerateAudioInputs()) {
        m_audioInputNames.append(device.name + (device.isDefault ? tr(" (default)") : QString()));
        m_audioInputIds.append(device.id);
    }
    const auto& savedInput = m_settings.settings().audio.microphoneDeviceId;
    if (!savedInput.isEmpty() && !m_audioInputIds.contains(savedInput)) {
        m_audioInputNames.append(tr("Unavailable saved microphone"));
        m_audioInputIds.append(savedInput);
    }
    m_audioOutputNames.clear();
    m_audioOutputIds.clear();
    m_audioOutputNames.append(tr("System default"));
    m_audioOutputIds.append(QString());
    const QList<AudioOutputDevice> audioOutputs = enumerateAudioOutputs();
    for (const AudioOutputDevice& device : audioOutputs) {
        QString label = device.name;
        if (device.isDefault) {
            label += tr(" (default)");
        }
        m_audioOutputNames.append(label);
        m_audioOutputIds.append(device.id);
    }
    const auto& output = m_settings.settings().audio;
    if (!output.followDefaultDevice && !output.outputDeviceId.isEmpty()
        && !m_audioOutputIds.contains(output.outputDeviceId)) {
        m_audioOutputNames.append(tr("Unavailable saved output"));
        m_audioOutputIds.append(output.outputDeviceId);
    }
    DR_LOG_INFO("Audio output devices: {} available", audioOutputs.size());
    emit audioDevicesChanged();
    emit audioSettingsChanged();
#endif
}

bool Application::initialize()
{
    const bool loaded = m_settings.load();

    m_startupWarnings = m_settings.warnings();
    for (const QString& warning : m_startupWarnings) {
        DR_LOG_WARN("Configuration: {}", warning.toStdString());
    }

    m_themeManager.setMode(toString(m_settings.settings().general.theme));
    connect(&m_themeManager, &ThemeManager::modeChanged, this, &Application::persistTheme);

    const AppSettings& settings = m_settings.settings();
    const StorageSettings& storage = settings.storage;
    m_outputDirectory =
        storage.outputDirectory.isEmpty() ? SettingsManager::defaultOutputDirectory() : storage.outputDirectory;

    m_library.setDirectory(m_outputDirectory);
    m_library.setReserve(reserveMiB());
    DR_LOG_INFO("Settings file: {}", m_settings.filePath().toStdString());
    DR_LOG_INFO("Replay output directory: {}", m_outputDirectory.toStdString());
    DR_LOG_INFO("Theme: {}", m_themeManager.mode().toStdString());

    m_captureCursor = settings.video.captureCursor;

    refreshAudioDevices();

    // Register the configured chords with Windows so saving also works while
    // another application is focused. Window shortcuts in QML remain a
    // fallback when registration is refused (for example when another process
    // already owns the chord).
    m_hotkeys = new GlobalHotkey(this);
    connect(m_hotkeys, &GlobalHotkey::activated, this, [this](int id) {
        if (id == 1) {
            saveReplay(m_settings.settings().instantSave.durationSeconds);
        } else if (id == 2) {
            requestSelectiveSave();
        } else if (id == 3) markMoment();
    });

    registerHotkeys(settings.hotkeys, true);

#ifdef DR_HAS_ENCODING
    // stopRecording() joins this thread before the replay engine is replaced.
    m_capture.setFrameCallback([this](const CaptureFrame& frame) {
        if (!m_replay) return;
        const auto before = m_pipeline.busy();
        m_pipeline.submit(*m_replay, frame, m_captureCursor);
        m_replay->reportCapturePressure(m_pipeline.busy() != before);
    });
    m_capture.setBeforeAcquire([this] {
        if (!m_replay) return;
        m_capture.setFrameRateLimit(m_replay->captureFps());
        m_pipeline.beforeAcquire(*m_replay);
    });

    m_exporter = new ReplayExporter(this);
    connect(m_exporter, &ReplayExporter::exportFinished, this,
            [this](quint64 id, bool success, const QString& error, const QString& path,
                   double requestedSeconds, double actualSeconds) {
                Q_UNUSED(id);
                if (success) {
                    const auto& options = m_settings.settings().notifications;
                    QStringList lines;
                    lines << (options.replaceDefaultMessage && !options.message.isEmpty() ? options.message : tr("Replay saved"));
                    if (!options.replaceDefaultMessage && !options.message.isEmpty()) lines << options.message;
                    if (options.showDuration) lines << tr("Duration: %1 s").arg(actualSeconds, 0, 'f', 1);
                    if (options.showFilename) lines << tr("Filename: %1").arg(QFileInfo(path).fileName());
                    if (options.showPath) lines << tr("Path: %1").arg(QDir::toNativeSeparators(QFileInfo(path).absolutePath()));
                    Q_UNUSED(requestedSeconds);
                    emit replaySaveFinished(true, lines.join(QLatin1Char('\n')), path);
                } else {
                    emit replaySaveFinished(false, tr("Replay export failed: %1").arg(error), path);
                }
            });
    DR_LOG_INFO("Replay export queue started (max 4 pending jobs)");
#endif

    if (settings.general.autoEnableReplayBuffer) {
        startReplayEngine(settings.video.monitorId);
    } else {
        DR_LOG_INFO("Replay buffer is disabled in settings");
    }

    m_statsTimer.start();

    if (!loaded) {
        DR_LOG_ERROR("Settings could not be fully loaded; running with validated defaults");
    }

    return true;
}

bool Application::instantHotkeyActive() const
{
    return m_hotkeys && m_hotkeys->isActive(1);
}

bool Application::selectiveHotkeyActive() const
{
    return m_hotkeys && m_hotkeys->isActive(2);
}

bool Application::registerHotkeys(const HotkeySettings& hotkeys, bool allowFallback)
{
    m_hotkeys->unregisterAll();
    QStringList messages;
    const bool instant = m_hotkeys->registerHotkey(1, hotkeys.instantSave, allowFallback);
    if (!m_hotkeys->lastError().isEmpty()) messages.append(m_hotkeys->lastError());
    const bool selective = m_hotkeys->registerHotkey(2, hotkeys.selectiveSave, allowFallback);
    if (!m_hotkeys->lastError().isEmpty()) messages.append(m_hotkeys->lastError());
    const bool marked = hotkeys.marker.isEmpty() || m_hotkeys->registerHotkey(3, hotkeys.marker, allowFallback);
    if (!hotkeys.marker.isEmpty() && !m_hotkeys->lastError().isEmpty()) messages.append(m_hotkeys->lastError());
    m_hotkeyStatus = messages.isEmpty() ? tr("Global shortcuts are active.") : messages.join('\n');
    DR_LOG_INFO("Hotkeys: {}", m_hotkeyStatus.toStdString());
    emit hotkeySettingsChanged();
    return instant && selective && marked;
}

void Application::markMoment()
{
#ifdef DR_HAS_ENCODING
    emit markerNotice(m_replay && m_replay->markMoment());
#else
    emit markerNotice(false);
#endif
}

int Application::markedSeconds() const
{
#ifdef DR_HAS_ENCODING
    if (m_selection && !m_selection->markers.empty())
        return int(std::ceil(frozenReplayDuration(*m_selection) - m_selection->markers.back()/1000.0)) + 5;
#endif
    return 0;
}

bool Application::applyHotkeys(const QString& instant, const QString& selective, const QString& marker)
{
    const QString first = GlobalHotkey::normalizedSequence(instant);
    const QString second = GlobalHotkey::normalizedSequence(selective);
    const QString third = GlobalHotkey::normalizedSequence(marker.trimmed());
    if (!marker.trimmed().isEmpty() && (third.isEmpty() || third == first || third == second)) {
        m_hotkeyStatus = tr("Choose a different shortcut for markers.");
        emit hotkeySettingsChanged();
        return false;
    }
    if (first.isEmpty() || second.isEmpty() || first == second) {
        m_hotkeyStatus = tr("Enter two different shortcuts with Ctrl, Alt, Shift or Win and a letter, digit, function or navigation key.");
        emit hotkeySettingsChanged();
        return false;
    }
    const AppSettings previous = m_settings.settings();
    HotkeySettings candidate{first, second, third};
    if (!registerHotkeys(candidate, false)) {
        const QString failure = m_hotkeyStatus;
        registerHotkeys(previous.hotkeys, true);
        m_hotkeyStatus = failure + '\n' + tr("Previous shortcuts retained.") + '\n' + m_hotkeyStatus;
        emit hotkeySettingsChanged();
        return false;
    }
    AppSettings updated = previous;
    updated.hotkeys = candidate;
    m_settings.setSettings(updated);
    if (!m_settings.save()) {
        m_settings.setSettings(previous);
        registerHotkeys(previous.hotkeys, true);
        m_hotkeyStatus = tr("Could not save settings. Previous shortcuts retained.") + '\n' + m_hotkeyStatus;
        emit hotkeySettingsChanged();
        return false;
    }
    emit hotkeySettingsChanged();
    return true;
}

void Application::stopRecording()
{
    m_library.setCapturePressure(false);
    endMicrophoneTest();
    m_capture.stop();
#ifdef DR_HAS_ENCODING
    delete m_replay;
    m_replay = nullptr;
    updateAudioWarning();
#endif
    m_pipeline = {};
}

void Application::shutdown()
{
    cancelSelectiveSave();
    m_statsTimer.stop();
    if (m_hotkeys != nullptr) {
        m_hotkeys->unregisterAll();
    }
#ifdef DR_HAS_ENCODING
    if (m_exporter != nullptr) {
        m_exporter->shutdown();
    }
#endif
    stopRecording();
}

void Application::startReplayEngine(const QString& monitorId)
{
#ifdef DR_HAS_ENCODING
    m_recordingError.clear();
    if (!resolveSources()) return;
    selectGame();
    const auto prepare = [this](const MonitorInfo& monitor, ID3D11Device* device, QString* error) {
        return prepareEncoder(monitor, device, error);
    };
    const bool ok = m_settings.settings().video.backend == CaptureBackend::Wgc
        ? m_capture.startWindow(m_windowTarget, m_captureCursor, &m_recordingError, prepare)
        : m_capture.start(monitorId, &m_recordingError, prepare);
    if (!ok) {
        DR_LOG_WARN("Replay buffer not started: {}", m_recordingError.toStdString());
    }
#else
    Q_UNUSED(monitorId);
    DR_LOG_WARN("Replay buffer is unavailable: this build has no video encoding support");
#endif
}

#ifdef DR_HAS_ENCODING
bool Application::prepareEncoder(const MonitorInfo& monitor, ID3D11Device* device, QString* error)
{
    auto settings = m_settings.settings();
    if (!m_runningGame.path.isEmpty()) {
        settings.video.fps = m_runningGame.fps;
        settings.video.preset = m_runningGame.preset;
        settings.video.bitrateMbps = m_runningGame.bitrateMbps;
        settings.video.maxBitrateMbps = 0;
    }
    m_capture.setFrameRateLimit(settings.video.fps);
    ReplayEngineConfig config;
    config.captureVendorId = monitor.adapterVendorId;
    config.profile = performanceProfile(settings.video.preset);
    config.codec = toString(settings.video.codec);
    config.size = settings.video.nativeResolution
        ? monitor.resolution : QSize(settings.video.width, settings.video.height);
    if (settings.video.backend == CaptureBackend::Wgc) {
        const auto bound = settings.video.nativeResolution ? QSize(7680, 4320) : config.size;
        auto size = monitor.resolution;
        if (size.width() > bound.width() || size.height() > bound.height())
            size.scale(bound, Qt::KeepAspectRatio);
        config.size = QSize(std::max(2, size.width() & ~1), std::max(2, size.height() & ~1));
    }
    config.fps = settings.video.fps;
    config.bitrateKbps = settings.video.bitrateMbps * 1000;
    config.maxBitrateKbps = (settings.video.maxBitrateMbps > 0 ? settings.video.maxBitrateMbps : settings.video.bitrateMbps * 2) * 1000;
    config.quality = settings.video.quality;
    config.rateControl = static_cast<int>(settings.video.rateControl);
    config.gopSeconds = settings.replayBuffer.gopSeconds;
    config.bufferSeconds = settings.replayBuffer.maxDurationSeconds;
    config.memoryLimitBytes =
        static_cast<size_t>(settings.replayBuffer.memoryLimitMiB) * 1024u * 1024u;
    config.systemAudioEnabled = settings.audio.systemAudioEnabled;
    config.talkKey = talkVirtualKey(settings.audio.talkKeyIndex);
    if (config.systemAudioEnabled && settings.audio.processMode) {
        config.audioPid = m_audioTarget.pid;
        config.audioPath = m_audioTarget.path;
        config.chatPath = m_chatTarget.path;
        if (settings.audio.processMode == 1 && !settings.audio.chatPath.isEmpty()) {
            config.chatPid = m_chatTarget.pid;
            config.chatProcessName = QFileInfo(m_chatTarget.path).fileName();
            config.chatVolume = settings.audio.chatVolume;
        }
        config.excludeAudioPid = settings.audio.processMode == 2;
        config.audioProcessName = (config.excludeAudioPid ? tr("Except %1") : tr("Only %1"))
            .arg(QFileInfo(m_audioTarget.path).fileName());
    }
    config.audioDeviceId =
        settings.audio.followDefaultDevice ? QString() : settings.audio.outputDeviceId;
    config.audioSampleRate = settings.audio.sampleRate;
    config.audioChannels = settings.audio.channels;
    config.audioBitrateKbps = settings.audio.bitrateKbps;
    config.audioVolume = settings.audio.systemVolume;
    config.mergeAudio = settings.audio.mergeAudio;
    config.microphoneEnabled = settings.audio.microphoneEnabled;
    config.microphoneDeviceId = settings.audio.microphoneDeviceId;
    config.microphoneVolume = settings.audio.microphoneVolume;
    config.noiseSuppression = settings.audio.noiseSuppression;
    config.echoCancellation = settings.audio.echoCancellation;

    switch (settings.video.encoder) {
    case EncoderBackend::Nvenc:
        config.preferredEncoder = QStringLiteral("h264_nvenc");
        break;
    case EncoderBackend::Amf:
        config.preferredEncoder = QStringLiteral("h264_amf");
        break;
    case EncoderBackend::Qsv:
        config.preferredEncoder = QStringLiteral("h264_qsv");
        break;
    case EncoderBackend::Software:
        config.preferredEncoder = QStringLiteral("libx264");
        break;
    case EncoderBackend::Auto:
        config.preferredEncoder.clear();
        break;
    }

    ReplayEngine* engine = new ReplayEngine();
    if (!engine->start(config, error, device)) {
        delete engine;
        return false;
    }
    m_previousFresh = 0;
    m_freshFps = 0;
    m_previousFrames = 0;
    m_encodedFps = 0;
    m_sampleTime.start();
    m_replay = engine;
    DR_LOG_INFO("Replay buffer records the last {} s in RAM ({} MiB limit, {} fps)",
                settings.replayBuffer.maxDurationSeconds, settings.replayBuffer.memoryLimitMiB,
                settings.video.fps);
    return true;
}
#endif

QString Application::version() const
{
    return QStringLiteral(DR_APP_VERSION);
}

QString Application::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

QString Application::buildType() const
{
#ifdef DR_BUILD_TYPE
    return QStringLiteral(DR_BUILD_TYPE);
#else
    return QStringLiteral("unknown");
#endif
}

QString Application::settingsPath() const
{
    return m_settings.filePath();
}

QString Application::captureResolution() const
{
    const QSize size = m_capture.stats().frameSize;
    return size.isEmpty() ? QString() : QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
}

QString Application::logPath() const
{
    return logging::currentFile();
}

bool Application::replayActive() const
{
#ifdef DR_HAS_ENCODING
    return m_replay != nullptr && m_replay->isRunning() && m_capture.isRunning();
#else
    return false;
#endif
}

QString Application::replayEncoder() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return m_replay->encoderName();
    }
#endif
    return {};
}

QString Application::replayError() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return m_replay->lastError();
    }
#endif
    return m_recordingError;
}

double Application::replayBufferSeconds() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return m_replay->stats().durationSeconds;
    }
#endif
    return 0.0;
}

double Application::replayMemoryMiB() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return static_cast<double>(m_replay->stats().memoryBytes) / (1024.0 * 1024.0);
    }
#endif
    return 0.0;
}

int Application::replayPacketCount() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return static_cast<int>(m_replay->stats().packetCount);
    }
#endif
    return 0;
}

int Application::replayGopCount() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return static_cast<int>(m_replay->stats().gopCount);
    }
#endif
    return 0;
}

int Application::replayEvictedPackets() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return static_cast<int>(m_replay->stats().evictedPackets);
    }
#endif
    return 0;
}

int Application::replayPendingExports() const
{
#ifdef DR_HAS_ENCODING
    if (m_exporter != nullptr) {
        return m_exporter->pendingJobs();
    }
#endif
    return 0;
}

void Application::updateAudioWarning()
{
#ifdef DR_HAS_ENCODING
    // An idle microphone, a closed talk key and 0% gain are all valid audio.
    const bool mic = m_replay && microphoneEnabled() && !microphoneActive();
    const bool system = m_replay && systemAudioEnabled() && !audioActive();
    QString warning;
    if (mic && system) warning = tr("No microphone or system audio. Check Audio settings.");
    else if (mic) warning = tr("Microphone unavailable. Check Audio settings.");
    else if (system) warning = tr("System audio unavailable. Check Audio settings.");
    if (m_replay && systemAudioEnabled() && !m_settings.settings().audio.chatPath.isEmpty()
        && !m_replay->chatActive()) {
        if (!warning.isEmpty()) warning += " ";
        warning += tr("Voice chat unavailable. Select the app again in Video.");
    }
    if (warning == m_audioWarning) return;
    m_audioWarning = warning;
    emit audioWarningChanged();
#endif
}

bool Application::microphoneActive() const
{
#ifdef DR_HAS_ENCODING
    return m_replay && m_replay->microphoneActive();
#else
    return false;
#endif
}

QString Application::microphoneDevice() const
{
#ifdef DR_HAS_ENCODING
    return m_replay ? m_replay->microphoneDeviceName() : QString();
#else
    return {};
#endif
}

int Application::audioInputIndex() const
{
    return std::max(0, static_cast<int>(m_audioInputIds.indexOf(m_settings.settings().audio.microphoneDeviceId)));
}

bool Application::audioActive() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return m_replay->audioActive();
    }
#endif
    return false;
}

QString Application::audioDevice() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay != nullptr) {
        return m_replay->audioDeviceName();
    }
#endif
    return {};
}

int Application::audioOutputIndex() const
{
    const AudioSettings& audio = m_settings.settings().audio;
    if (audio.followDefaultDevice || audio.outputDeviceId.isEmpty()) {
        return 0;
    }
    const int index = m_audioOutputIds.indexOf(audio.outputDeviceId);
    return index >= 0 ? index : 0;
}

bool Application::systemAudioEnabled() const
{
    return m_settings.settings().audio.systemAudioEnabled;
}

int Application::audioVolume() const
{
    return m_settings.settings().audio.systemVolume;
}

int Application::audioBitrateKbps() const
{
    return m_settings.settings().audio.bitrateKbps;
}

void Application::dismissEditorGuide()
{
    if (!needsEditorGuide()) return;
    auto settings = m_settings.settings();
    settings.general.editorGuideSeen = true;
    m_settings.setSettings(settings);
    if (!m_settings.save()) DR_LOG_WARN("Could not save editor guide preference");
}

// A gain change never applies pending device/codec choices or resets the ring.
// Drag events update only the atomic value read by the audio thread.
bool Application::setRecordingGain(int percent, bool persist)
{
    percent = std::clamp(percent, 0, kMaxMicrophoneVolume);
#ifdef DR_HAS_ENCODING
    if (m_probe) m_probe->setGain(percent);
    if (m_replay) m_replay->setMicrophoneVolume(percent);
#endif
    if (!persist || percent == microphoneVolume()) return true;
    const auto previous = m_settings.settings();
    auto updated = previous;
    updated.audio.microphoneVolume = percent;
    m_settings.setSettings(updated);
    if (!m_settings.save()) {
        m_settings.setSettings(previous);
#ifdef DR_HAS_ENCODING
        if (m_probe) m_probe->setGain(previous.audio.microphoneVolume);
        if (m_replay) m_replay->setMicrophoneVolume(previous.audio.microphoneVolume);
#endif
        emit audioSettingsChanged();
        return false;
    }
    emit audioSettingsChanged();
    return true;
}

bool Application::applyAudioSettings(int deviceIndex, bool enabled, int volume, int bitrateKbps,
                                     int inputIndex, bool microphoneEnabled, int microphoneVolume, bool mergeAudio, bool noiseSuppression, bool echoCancellation)
{
    if (deviceIndex < 0 || deviceIndex >= m_audioOutputIds.size()) return false;
    AudioSettings audio = m_settings.settings().audio;
    audio.systemAudioEnabled = enabled;
    audio.systemVolume = std::clamp(volume, 0, 100);
    if (inputIndex < 0 || inputIndex >= m_audioInputIds.size()) return false;
    audio.mergeAudio = mergeAudio;
    audio.microphoneEnabled = microphoneEnabled;
    audio.microphoneDeviceId = m_audioInputIds.at(inputIndex);
    audio.microphoneVolume = std::clamp(microphoneVolume, 0, kMaxMicrophoneVolume);
    audio.noiseSuppression = noiseSuppression;
    audio.echoCancellation = echoCancellation;
    audio.bitrateKbps = std::clamp(bitrateKbps, 64, 320);
    if (deviceIndex > 0) {
        audio.followDefaultDevice = false;
        audio.outputDeviceId = m_audioOutputIds.at(deviceIndex);
    } else {
        audio.followDefaultDevice = true;
        audio.outputDeviceId.clear();
    }

    const AppSettings previous = m_settings.settings();
    AppSettings settings = previous;
    settings.audio = audio;
    m_settings.setSettings(settings);
    if (!m_settings.save()) {
        m_settings.setSettings(previous);
        DR_LOG_WARN("Audio settings could not be saved");
        return false;
    }

    const QString deviceLabel =
        audio.followDefaultDevice ? tr("system default") : audio.outputDeviceId;
    DR_LOG_INFO("Audio settings updated: enabled={}, device='{}', volume={}, mic={}%, bitrate={} kbps",
                enabled, deviceLabel.toStdString(), audio.systemVolume, audio.microphoneVolume, audio.bitrateKbps);

#ifdef DR_HAS_ENCODING
    auto volumeOnly = previous.audio;
    volumeOnly.microphoneVolume = audio.microphoneVolume;
    volumeOnly.mergeAudio = audio.mergeAudio;
    const bool needsRestart = audio != volumeOnly;
    const bool layoutChanged = audio.mergeAudio != previous.audio.mergeAudio;
    const bool layoutOk = needsRestart || !layoutChanged || !replayActive()
        || m_replay->setMergeAudio(audio.mergeAudio);
    if (layoutOk && !needsRestart && m_replay) m_replay->setMicrophoneVolume(audio.microphoneVolume);
    // A running video engine does not guarantee that WASAPI reopened the mic.
    // Do not acknowledge a change to the recording mix if it lost an input.
    const bool restartingAudio = needsRestart && replayActive();
    const bool restartOk = layoutOk && (!restartingAudio || (restartRecording()
        && (!audio.microphoneEnabled || microphoneActive())
        && (!audio.systemAudioEnabled || audioActive())));
    if (!restartOk) {
        m_settings.setSettings(previous);
        if (!m_settings.save()) DR_LOG_WARN("Could not restore audio settings");
        if (restartingAudio && !restartRecording()) DR_LOG_WARN("Previous audio configuration could not restart");
    }
#endif

    emit audioSettingsChanged();
    emit replayStatsChanged();
#ifdef DR_HAS_ENCODING
    return restartOk;
#else
    return true;
#endif
}

bool Application::notificationsVisualEnabled() const
{
    return m_settings.settings().notifications.visualEnabled;
}

int Application::notificationDurationMs() const
{
    return m_settings.settings().notifications.durationMs;
}

void Application::excludeWindowFromCapture(QWindow* window) const
{
#ifdef Q_OS_WIN
    if (window && !SetWindowDisplayAffinity(reinterpret_cast<HWND>(window->winId()), 0x00000011)) {
        DR_LOG_WARN("Could not exclude notification from capture (Windows error {})", GetLastError());
    }
#else
    Q_UNUSED(window);
#endif
}

QScreen* Application::recordingScreen() const
{
    const auto monitors = MonitorManager::enumerate();
    MonitorInfo monitor;
    QScreen* result = QGuiApplication::primaryScreen();
    if (MonitorManager::resolve(m_settings.settings().video.monitorId, monitors, &monitor)) {
        for (QScreen* screen : QGuiApplication::screens()) {
            if (screen->name().compare(monitor.deviceName, Qt::CaseInsensitive) == 0) {
                result = screen;
                break;
            }
        }
    }
    // QGuiApplication owns screens; QML must never delete one returned by an invokable.
    if (result)
        QQmlEngine::setObjectOwnership(result, QQmlEngine::CppOwnership);
    return result;
}

QString Application::notificationPosition() const
{
    return toString(m_settings.settings().notifications.position);
}

QString Application::notificationMessage() const
{
    return m_settings.settings().notifications.message;
}

bool Application::notificationReplaceDefault() const { return m_settings.settings().notifications.replaceDefaultMessage; }

bool Application::notificationShowDuration() const { return m_settings.settings().notifications.showDuration; }
bool Application::notificationShowFilename() const { return m_settings.settings().notifications.showFilename; }
bool Application::notificationShowPath() const { return m_settings.settings().notifications.showPath; }

bool Application::setNotificationSettings(const QString& position, const QString& message, bool duration, bool filename, bool path, bool replaceDefault)
{
    const auto parsed = notificationPositionFromString(position);
    if (toString(parsed) != position || message.size() > 120) return false;
    const AppSettings previous = m_settings.settings();
    AppSettings updated = previous;
    updated.notifications.position = parsed;
    updated.notifications.message = message;
    updated.notifications.replaceDefaultMessage = replaceDefault;
    updated.notifications.showDuration = duration;
    updated.notifications.showFilename = filename;
    updated.notifications.showPath = path;
    m_settings.setSettings(updated);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    emit notificationSettingsChanged();
    return true;
}

bool Application::closeToTray() const
{
    return m_settings.settings().general.closeToTray;
}

bool Application::startMinimized() const
{
    return m_settings.settings().general.startMinimized;
}

void Application::playNotificationSound(bool success)
{
    if (!m_settings.settings().notifications.soundEnabled) {
        return;
    }
#ifdef Q_OS_WIN
    MessageBeep(success ? MB_ICONASTERISK : MB_ICONHAND);
#else
    Q_UNUSED(success);
#endif
}

bool Application::chooseRecordingDirectory()
{
    const auto path = QFileDialog::getExistingDirectory(nullptr, tr("Choose a recording folder"), m_outputDirectory);
    return path.isEmpty() || setRecordingDirectory(path);
}

bool Application::setRecordingDirectory(const QString& path)
{
    if (!QDir::isAbsolutePath(path) || !QFileInfo(path).isDir() || m_library.progress() >= 0 || m_library.sequenceBusy()
        || replayPendingExports() > 0) return false;
    const auto folder = QDir(path).canonicalPath();
    if (folder.isEmpty()) return false;
    QTemporaryFile test(QDir(folder).filePath(".dr-write-test-XXXXXX"));
    if (!test.open()) return false;

    const auto previous = m_settings.settings();
    auto next = previous;
    next.storage.outputDirectory = folder;
    m_settings.setSettings(next);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    m_outputDirectory = folder;
    m_library.setDirectory(folder);
    emit outputDirectoryChanged();
    return true;
}

bool Application::setReserveMiB(int mib)
{
    if (mib < 0 || mib > 1024 * 1024) return false;
    const auto previous = m_settings.settings();
    auto next = previous;
    next.storage.minFreeSpaceMiB = mib;
    m_settings.setSettings(next);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    m_library.setReserve(mib);
    emit outputDirectoryChanged();
    return true;
}

bool Application::setOutputFormat(int index)
{
    if (index < 0 || index > 1) return false;
    const AppSettings previous = m_settings.settings();
    AppSettings updated = previous;
    updated.storage.container = index == 1 ? ContainerFormat::Mkv : ContainerFormat::Mp4;
    m_settings.setSettings(updated);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    emit outputFormatChanged();
    return true;
}

bool Application::setInstantSaveSeconds(int seconds)
{
    if (seconds < 1 || seconds > 1800) return false;
    const AppSettings previous = m_settings.settings();
    AppSettings updated = previous;
    updated.instantSave.durationSeconds = seconds;
    m_settings.setSettings(updated);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    emit instantSaveSecondsChanged();
    return true;
}

void Application::saveInstantReplay()
{
    saveReplay(m_settings.settings().instantSave.durationSeconds);
}

int Application::initialReplayDuration() const
{
    return dr::initialReplayDuration(m_settings.settings().selectiveSave, selectiveSaveSeconds());
}

int Application::replayPresetLimit() const { return kMaxReplayPresets; }

QString Application::changeReplayPreset(int oldSeconds, int newSeconds)
{
    const AppSettings previous = m_settings.settings();
    AppSettings updated = previous;
    switch (dr::changeReplayPreset(updated.selectiveSave, oldSeconds, newSeconds)) {
    case PresetResult::Ok: break;
    case PresetResult::Duplicate: return tr("This duration is already in the list.");
    case PresetResult::Full: return tr("You can keep up to 10 durations.");
    case PresetResult::Missing: return tr("This duration has already been removed.");
    case PresetResult::LastRequired: return tr("Keep one duration when both other choices are disabled.");
    case PresetResult::OutOfRange: return tr("Enter a duration between 1 second and 30 minutes.");
    }
    m_settings.setSettings(updated);
    if (!m_settings.save()) {
        m_settings.setSettings(previous);
        return tr("Could not save presets. Previous settings retained.");
    }
    emit replayPresetsChanged();
    return {};
}

void Application::requestSelectiveSave()
{
#ifdef DR_HAS_ENCODING
    // Repeated hotkeys must neither move the endpoint nor prolong retention.
    if (m_selection) return;
    if (!m_replay || !m_replay->isRunning()) {
        emit replaySaveFinished(false, tr("The replay buffer is not running yet."), {});
        return;
    }
    auto snapshot = std::make_unique<ReplayExportJob>();
    QString error;
    m_selectionTime = QDateTime::currentDateTime();
    if (!m_replay->createSnapshotWithAudio(std::numeric_limits<int>::max(),
            &snapshot->packets, &snapshot->streamInfo, &snapshot->audioPackets,
            &snapshot->audioInfo, &snapshot->audioStartPts, &error, &snapshot->micPackets, &snapshot->chatPackets)) {
        emit replaySaveFinished(false, tr("Snapshot failed: %1").arg(error), {});
        return;
    }
    // createSnapshotWithAudio already bounds both tracks to the video endpoint.
    snapshot->markers = m_replay->markersFor(snapshot->packets);
    m_selectionHasMicrophone = m_replay->recordedMicrophone();
    m_selectionHasSystem = m_replay->recordedSystemAudio();
    m_selectionAudioMerged = m_selectionHasMicrophone && m_selectionHasSystem
        && m_settings.settings().audio.mergeAudio;
    m_selection = std::move(snapshot);
    m_selectionTimer.start(m_settings.settings().selectiveSave.menuTimeoutSeconds * 1000);
    emit selectiveSaveChanged();
    emit selectiveSaveRequested();
#else
    emit replaySaveFinished(false, tr("This build has no video encoding support."), {});
#endif
}

double Application::selectiveSaveSeconds() const
{
#ifdef DR_HAS_ENCODING
    return m_selection ? frozenReplayDuration(*m_selection) : 0.0;
#else
    return 0.0;
#endif
}

void Application::cancelSelectiveSave()
{
    m_selectionTimer.stop();
#ifdef DR_HAS_ENCODING
    if (!m_selection) return;
    m_selection.reset();
    m_selectionHasMicrophone = m_selectionHasSystem = m_selectionAudioMerged = false;
#endif
    emit selectiveSaveChanged();
    emit selectiveSaveClosed();
}

bool Application::saveSelectiveReplay(double seconds, bool includeMicrophone)
{
#ifdef DR_HAS_ENCODING
    if (!m_selection || !std::isfinite(seconds) || seconds <= 0) {
        emit replaySaveFinished(false, tr("The selection expired or its duration is invalid."), {});
        return false;
    }
    if (!includeMicrophone && m_selectionAudioMerged) {
        emit replaySaveFinished(false, tr("To save without the microphone, turn off audio merging."), {});
        return false;
    }
    const auto audio = includeMicrophone || !m_selectionHasMicrophone ? ReplayAudioChoice::Both
        : m_selectionHasSystem ? ReplayAudioChoice::SystemOnly : ReplayAudioChoice::Silent;
    ReplayExportJob job = selectFrozenReplay(*m_selection, seconds, audio);
    if (audio == ReplayAudioChoice::SystemOnly && job.audioPackets.empty()) {
        emit replaySaveFinished(false, tr("System-only audio is unavailable. Try again after the buffer has recorded audio."), {});
        return false;
    }
    if (!enqueueReplay(std::move(job), m_selectionTime)) return false;
    if (m_settings.settings().selectiveSave.rememberLastDuration) {
        const AppSettings previous = m_settings.settings();
        AppSettings updated = m_settings.settings();
        updated.selectiveSave.lastDurationSeconds = std::clamp(static_cast<int>(std::lround(seconds)), 1, 1800);
        m_settings.setSettings(std::move(updated));
        if (!m_settings.save()) {
            m_settings.setSettings(previous);
            DR_LOG_WARN("Could not persist the last replay duration; previous value retained");
        } else {
            emit lastReplayDurationChanged();
        }
    }
    cancelSelectiveSave();
    return true;
#else
    Q_UNUSED(seconds);
    return false;
#endif
}

QStringList Application::videoMonitorNames() const
{
    QStringList names;
    for (const MonitorInfo& monitor : MonitorManager::enumerate()) {
        const QString display = monitor.deviceName.section(QLatin1Char('\\'), -1);
        names.append(QStringLiteral("%1 — %2 (%3×%4)%5")
                         .arg(display, monitor.friendlyName)
                         .arg(monitor.resolution.width()).arg(monitor.resolution.height())
                         .arg(monitor.primary ? tr(" — primary") : QString()));
    }
    return names;
}

QStringList Application::videoMonitorIds() const
{
    QStringList ids;
    for (const MonitorInfo& monitor : MonitorManager::enumerate()) ids.append(monitor.id);
    return ids;
}

int Application::videoMonitorIndex() const
{
    const QStringList ids = videoMonitorIds();
    const int index = ids.indexOf(m_settings.settings().video.monitorId);
    return index < 0 ? 0 : index;
}

int Application::videoResolutionIndex() const
{
    const VideoSettings& video = m_settings.settings().video;
    if (video.nativeResolution) return 0;
    if (video.width == 1280 && video.height == 720) return 1;
    if (video.width == 2560 && video.height == 1440) return 3;
    return 2;
}

bool Application::canUseVideoResolution(int resolutionIndex, int monitorIndex) const
{
    if (resolutionIndex == 0) return true;
    const QList<MonitorInfo> monitors = MonitorManager::enumerate();
    const QStringList ids = videoMonitorIds();
    if (ids.isEmpty()) return false;
    const int idIndex = std::clamp(monitorIndex, 0, static_cast<int>(ids.size()) - 1);
    MonitorInfo monitor;
    if (!MonitorManager::resolve(ids.value(idIndex), monitors, &monitor)) return false;
    const QSize requested = resolutionIndex == 1 ? QSize(1280, 720)
        : resolutionIndex == 2 ? QSize(1920, 1080)
        : resolutionIndex == 3 ? QSize(2560, 1440) : QSize();
    return !requested.isEmpty() && requested.width() <= monitor.resolution.width()
        && requested.height() <= monitor.resolution.height();
}

QVariantMap Application::recordingStats() const
{
#ifdef DR_HAS_ENCODING
    if (m_replay) {
        return {{"gamePeak",m_gameMeter},{"chatPeak",m_chatMeter},{"privateMiB",m_privateMiB}, {"retainedMiB",ReplayBuffer::retainedBytes()/1048576.0},
                {"talking", m_replay->talkActive()}, {"limitMiB", int(m_replay->effectiveLimit() >> 20)},
                {"total", m_replay->totalGpuLoad()}, {"load", m_replay->externalGpuLoad()}, {"target", m_replay->captureFps()},
                {"fresh",m_freshFps}, {"repeated",std::max(0.0,m_encodedFps-m_freshFps)}, {"path",m_replay->framePath()},
                {"activeFps",m_replay->configuredFps()}, {"queueLimited",m_replay->queueLimited()},
                {"encoded", m_encodedFps}, {"idle", m_replay->idle()},
                {"busy", qulonglong(m_replay->busyFrames())},
                {"superseded", qulonglong(m_replay->supersededFrames())},
                {"restarts", qulonglong(m_replay->encoderRestarts())}};
    }
#endif
    return {{"gamePeak",0.0},{"chatPeak",0.0},{"privateMiB",0.0}, {"retainedMiB",0.0}, {"talking", false}, {"limitMiB", replayMemoryLimitMiB()}, {"total", -1.0}, {"load", -1.0}, {"target", 0},
            {"fresh",0.0}, {"repeated",0.0}, {"path",0}, {"activeFps",0}, {"queueLimited",false}, {"encoded", 0.0}, {"idle", false}, {"busy", 0}, {"superseded", 0}, {"restarts", 0}};
}

void Application::sessionLocked(bool locked)
{
    if (locked == m_locked) return;
    m_locked = locked;
    if (locked) {
        endMicrophoneTest();
        m_resumeOnUnlock = replayActive();
        if (m_resumeOnUnlock) {
            cancelSelectiveSave();
            stopRecording();
            emit replayStatsChanged();
        }
    } else if (m_resumeOnUnlock) {
        m_resumeOnUnlock = false;
        setRecordingEnabled(true);
    }
}

bool Application::setRecordingEnabled(bool enabled)
{
#ifdef DR_HAS_ENCODING
    if (m_locked) {
        if (!enabled) m_resumeOnUnlock = false;
        return !enabled;
    }
    if (enabled && replayActive()) return true;
    if (enabled) {
        const bool ok = restartRecording();
        emit replayStatsChanged();
        return ok;
    }
    cancelSelectiveSave();
    stopRecording();
    emit replayStatsChanged();
    return true;
#else
    Q_UNUSED(enabled);
    return false;
#endif
}

bool Application::restartRecording()
{
#ifdef DR_HAS_ENCODING
    stopRecording();
    startReplayEngine(m_settings.settings().video.monitorId);
    if (!replayActive()) return false;
#endif
    return true;
}

bool Application::applyVideoSettings(int fps, int bitrateMbps, int encoderIndex, const QString& monitorId, int resolutionIndex, int rateControlIndex, int codecIndex, int profileIndex)
{
    if (profileIndex < 0 || profileIndex > 2 || (fps != 30 && fps != 45 && fps != 60)) return false;
    if (codecIndex < 0 || codecIndex > 2 || (codecIndex != 0 && encoderIndex == 4)) return false;
    const QStringList monitorIds = videoMonitorIds();
    const int selectedMonitorIndex = monitorIds.indexOf(monitorId);
    if (selectedMonitorIndex < 0 || !canUseVideoResolution(resolutionIndex, selectedMonitorIndex)) {
        DR_LOG_WARN("Video settings rejected: resolution exceeds the selected display or selection is invalid");
        return false;
    }

    AppSettings previous = m_settings.settings();
    AppSettings updated = previous;
    updated.video.monitorId = monitorId;
    updated.video.codec = static_cast<VideoCodec>(codecIndex);
    updated.video.nativeResolution = resolutionIndex == 0;
    if (resolutionIndex == 1) { updated.video.width = 1280; updated.video.height = 720; }
    else if (resolutionIndex == 3) { updated.video.width = 2560; updated.video.height = 1440; }
    else { updated.video.width = 1920; updated.video.height = 1080; }
    updated.video.rateControl = static_cast<RateControl>(std::clamp(rateControlIndex, 0, 2));
    updated.video.fps = fps;
    updated.video.preset = profileName(static_cast<PerformanceProfile>(profileIndex));
    updated.video.bitrateMbps = std::clamp(bitrateMbps, 1, 200);
    updated.video.encoder = static_cast<EncoderBackend>(std::clamp(encoderIndex, 0, 4));
    if (updated.video.monitorId == previous.video.monitorId
        && updated.video.nativeResolution == previous.video.nativeResolution
        && updated.video.width == previous.video.width && updated.video.height == previous.video.height
        && updated.video.rateControl == previous.video.rateControl
        && updated.video.fps == previous.video.fps
        && updated.video.preset == previous.video.preset
        && updated.video.bitrateMbps == previous.video.bitrateMbps
        && updated.video.codec == previous.video.codec
        && updated.video.encoder == previous.video.encoder) {
        return true;
    }

    m_settings.setSettings(updated);
    if (!m_settings.save()) {
        m_settings.setSettings(previous);
        DR_LOG_WARN("Video settings could not be saved");
        return false;
    }

#ifdef DR_HAS_ENCODING
    const bool wasRunning = m_replay != nullptr && m_replay->isRunning();
    if (wasRunning) {
        if (!restartRecording()) {
            m_settings.setSettings(previous);
            if (!m_settings.save()) DR_LOG_WARN("Could not persist restored video settings");
            if (!restartRecording()) DR_LOG_WARN("Previous video configuration could not restart");
            emit videoSettingsChanged();
            emit replayStatsChanged();
            return false;
        }
        DR_LOG_INFO("Replay buffer restarted to apply video settings");
    }
#endif
    emit videoSettingsChanged();
    emit replayStatsChanged();
    return true;
}

bool Application::applyReplayBufferSettings(int durationSeconds, int memoryLimitMiB)
{
    AppSettings previous = m_settings.settings();
    AppSettings updated = previous;
    updated.replayBuffer.maxDurationSeconds = std::clamp(durationSeconds, 5, 1800);
    updated.replayBuffer.memoryLimitMiB = std::clamp(memoryLimitMiB, 128, 32768);
    if (updated.replayBuffer.maxDurationSeconds == previous.replayBuffer.maxDurationSeconds
        && updated.replayBuffer.memoryLimitMiB == previous.replayBuffer.memoryLimitMiB) {
        return true;
    }

    m_settings.setSettings(updated);
    if (!m_settings.save()) {
        m_settings.setSettings(previous);
        DR_LOG_WARN("Replay buffer settings could not be saved");
        return false;
    }

#ifdef DR_HAS_ENCODING
    if (m_replay)
        m_replay->setBufferLimits(updated.replayBuffer.maxDurationSeconds,
            size_t(updated.replayBuffer.memoryLimitMiB) * 1024 * 1024);
#endif
    emit replayBufferSettingsChanged();
    emit replayStatsChanged();
    return true;
}

void Application::toggleReplayBuffer()
{
    setRecordingEnabled(!replayActive());
}

void Application::openReplayFolder()
{
    QDir directory(m_outputDirectory);
    if (!directory.exists()) {
        directory.mkpath(QStringLiteral("."));
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_outputDirectory));
}

bool Application::setLanguage(const QString& language)
{
    if (language != QStringLiteral("system") && language != QStringLiteral("english") && language != QStringLiteral("russian")) return false;
    AppSettings updated = m_settings.settings();
    updated.general.language = languageFromString(language);
    const AppSettings previous = m_settings.settings();
    m_settings.setSettings(updated);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    emit languageChanged();
    return true;
}

void Application::setTheme(const QString& mode)
{
    m_themeManager.setMode(mode);
}

bool Application::saveReplay(double seconds)
{
#ifdef DR_HAS_ENCODING
    // The window shortcut, the global hook and the dialog can all observe the
    // same physical key press. Ignore the duplicate instead of writing two
    // files.
    if (m_lastSaveRequest.isValid() && m_lastSaveRequest.elapsed() < 400) {
        return true;
    }
    m_lastSaveRequest.restart();

    if (m_replay == nullptr || !m_replay->isRunning() || !std::isfinite(seconds) || seconds <= 0.0) {
        DR_LOG_WARN("Replay save requested while the buffer is not running");
        emit replaySaveFinished(false, tr("The replay buffer is not running yet."), QString());
        return false;
    }
    if (m_exporter == nullptr) {
        emit replaySaveFinished(false, tr("The replay export queue is not available."), QString());
        return false;
    }

    // Freeze the range now: interaction with the dialog or the time spent in
    // the queue must not move the end of the clip.
    std::vector<ReplayPacketPtr> packets;
    VideoStreamInfo streamInfo;
    std::vector<ReplayPacketPtr> audioPackets, micPackets, chatPackets;
    AudioStreamInfo audioInfo;
    int64_t audioStartPts = 0;
    QString error;
    if (!m_replay->createSnapshotWithAudio(seconds, &packets, &streamInfo, &audioPackets,
                                           &audioInfo, &audioStartPts, &error, &micPackets, &chatPackets)) {
        DR_LOG_WARN("Replay snapshot failed: {}", error.toStdString());
        emit replaySaveFinished(false, tr("Snapshot failed: %1").arg(error), QString());
        return false;
    }

    ReplayExportJob job;
    job.packets = std::move(packets);
    job.streamInfo = streamInfo;
    job.audioPackets = std::move(audioPackets);
    job.markers = m_replay->markersFor(job.packets);
    job.micPackets = std::move(micPackets);
    job.chatPackets = std::move(chatPackets);
    job.audioInfo = audioInfo;
    job.audioStartPts = audioStartPts;
    job.requestedSeconds = seconds;
    return enqueueReplay(std::move(job), QDateTime::currentDateTime());
#else
    Q_UNUSED(seconds);
    emit replaySaveFinished(false, tr("This build has no video encoding support."), QString());
    return false;
#endif
}

#ifdef DR_HAS_ENCODING
bool Application::enqueueReplay(ReplayExportJob job, const QDateTime& requestedAt)
{
    if (!m_exporter || job.packets.empty()) {
        emit replaySaveFinished(false, tr("The replay export queue or snapshot is not available."), {});
        return false;
    }
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) {
        // Ring packets are already allocated. Budget for their replacement
        // during a slow write, counting shared video/audio across jobs once.
        const quint64 reserve = std::min<quint64>(256ull << 20, memory.ullTotalPhys / 16);
        const quint64 budget = memory.ullAvailPhys - std::min<quint64>(reserve, memory.ullAvailPhys);
        if (m_exporter->pendingRingBytes(job) > budget) {
            emit replaySaveFinished(false, tr("Low memory. Choose a shorter replay or wait for the current save to finish."), {});
            return false;
        }
    }
    const double actualSeconds = frozenReplayDuration(job);
    const double seconds = job.requestedSeconds;
    const StorageSettings& storage = m_settings.settings().storage;
    job.outputDirectory = m_outputDirectory;
    job.reservedBytes = quint64(storage.minFreeSpaceMiB) << 20;
    const quint64 required = estimatedReplayBytes(job);
    const qint64 available = replayAvailableBytes(job.outputDirectory);
    if (insufficientReplaySpace(available, required)) {
        emit replaySaveFinished(false, replayInsufficientSpaceMessage(available, required), {});
        return false;
    }
    job.fileNameBase = replayFileNameBase(requestedAt, actualSeconds);
    job.extension = toString(storage.container);
    job.formatName = storage.container == ContainerFormat::Mkv
        ? QStringLiteral("matroska") : QStringLiteral("mp4");
    const QString baseName = job.fileNameBase;
    const QString extension = job.extension;
    const quint64 id = m_exporter->enqueue(std::move(job));
    if (id == 0) {
        emit replaySaveFinished(
            false, tr("The export queue is full. Try again when the current save finishes."),
            QString());
        return false;
    }

    emit replayStatsChanged();
    DR_LOG_INFO("Replay export queued: id={}, requested={:.1f} s, available={:.1f} s, name={}.{}",
                id, seconds, actualSeconds, baseName.toStdString(), extension.toStdString());
    return true;
}
#endif

void Application::persistTheme()
{
    AppSettings updated = m_settings.settings();
    if (updated.general.theme == m_themeManager.themeMode()) {
        return;
    }
    updated.general.theme = m_themeManager.themeMode();
    m_settings.setSettings(updated);

    if (!m_settings.save()) {
        for (const QString& warning : m_settings.warnings()) {
            DR_LOG_ERROR("Failed to persist theme: {}", warning.toStdString());
        }
    } else {
        DR_LOG_INFO("Theme changed to {}", m_themeManager.mode().toStdString());
    }
}

void Application::openSettingsFolder()
{
    const QFileInfo info(m_settings.filePath());
    QDir().mkpath(info.absolutePath());
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
}

void Application::openLogFolder()
{
    const QString path = logging::currentFile();
    if (path.isEmpty()) {
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}

void Application::openOutputFolder()
{
    QDir directory(m_outputDirectory);
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        DR_LOG_ERROR("Cannot create replay output directory: {}", m_outputDirectory.toStdString());
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_outputDirectory));
}

}  // namespace dr
