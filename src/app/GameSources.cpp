#include "app/Application.hpp"
#include <QFileInfo>
#include <QHash>
#include <tlhelp32.h>
#include <algorithm>
#ifdef DR_HAS_ENCODING
#include "replay/ReplayEngine.hpp"
#endif

namespace dr {
namespace {
constexpr unsigned talkKeys[] = {0, 'V', 'C', VK_F6, VK_F7, VK_F8, VK_XBUTTON1, VK_XBUTTON2, VK_RCONTROL};
// WASAPI includes child processes. Do not select overlapping process trees.
bool disjointSources(DWORD first, DWORD second)
{
    if (!first || !second || first == second) return false;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    QHash<DWORD, DWORD> parents;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do { parents.insert(entry.th32ProcessID, entry.th32ParentProcessID); }
        while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    if (!parents.contains(first) || !parents.contains(second)) return false;
    const auto separate = [&](DWORD child, DWORD other) {
        for (auto n = parents.size(); child && n > 0; --n) {
            child = parents.value(child);
            if (child == other) return false;
        }
        return !child;
    };
    return separate(first, second) && separate(second, first);
}
bool sameFile(const QString& a, const QString& b) { return !a.compare(b, Qt::CaseInsensitive); }
}

unsigned Application::talkVirtualKey(int index)
{
    return index >= 0 && index < int(std::size(talkKeys)) ? talkKeys[index] : 0;
}

void Application::refreshWindows()
{
    m_windows = appWindows();
    emit windowsChanged();
    emit sourcesChanged();
}

QStringList Application::windowLabels() const
{
    QStringList names;
    for (const auto& w : m_windows) names << w.label();
    return names;
}

QVariantMap Application::sources() const
{
    const auto& s = m_settings.settings();
    auto index = [&](const AppWindow& item, const QString& path) {
        const auto chosen = findWindow(m_windows, path, item.handle);
        for (int i = 0; i < m_windows.size(); ++i)
            if (chosen.handle == m_windows[i].handle) return i + 1;
        return -1;
    };
    return {{"window", s.video.backend == CaptureBackend::Wgc ? index(m_windowTarget, s.video.windowPath) : 0},
            {"windowName", QFileInfo(s.video.windowPath).fileName()},
            {"mode", s.audio.processMode}, {"audio", s.audio.processMode ? index(m_audioTarget, s.audio.processPath) : 0},
            {"chat", s.audio.chatPath.isEmpty() ? 0 : index(m_chatTarget, s.audio.chatPath)},
            {"chatName", QFileInfo(s.audio.chatPath).fileName()}, {"chatVolume", s.audio.chatVolume},
            {"audioName", QFileInfo(s.audio.processPath).fileName()}, {"talkKey", s.audio.talkKeyIndex},
            {"game", QFileInfo(m_runningGame.path).fileName()}, {"fps", m_runningGame.fps},
            {"mbps", m_runningGame.bitrateMbps}};
}

QVariantList Application::gameProfiles() const
{
    QVariantList result;
    for (const auto& game : m_settings.settings().games)
        result.append(QVariantMap{{"name", QFileInfo(game.path).fileName()}, {"fps", game.fps},
            {"mbps", game.bitrateMbps}, {"profile", int(performanceProfile(game.preset))}});
    return result;
}

bool Application::resolveSources()
{
    const auto& s = m_settings.settings();
    const bool video = s.video.backend == CaptureBackend::Wgc;
    const bool audio = s.audio.systemAudioEnabled && s.audio.processMode != 0;
    if (!video && !audio) return true;
    const auto windows = appWindows();
    if (video) {
        const auto selected = findWindow(windows, s.video.windowPath, m_windowTarget.handle);
        if (!selected.valid() || (m_windowTarget.pid && m_windowTarget.pid != selected.pid)) {
            m_recordingError = tr("Select the window again in Games. Desktop capture remains off.");
            return false;
        }
        m_windowTarget = selected;
    }
    if (audio) {
        const auto selected = findWindow(windows, s.audio.processPath, m_audioTarget.handle);
        if (!selected.valid() || (m_audioTarget.pid && m_audioTarget.pid != selected.pid)) {
            m_recordingError = tr("Select the audio application again in Games.");
            return false;
        }
        m_audioTarget = selected;
        if (!s.audio.chatPath.isEmpty()) {
            const auto chat = findWindow(windows, s.audio.chatPath, m_chatTarget.handle);
            if (s.audio.processMode != 1 || !chat.valid() || (m_chatTarget.pid && m_chatTarget.pid != chat.pid)
                || !disjointSources(selected.pid, chat.pid)) {
                m_recordingError = tr("Choose independent game and voice chat applications in Video.");
                return false;
            }
            m_chatTarget = chat;
        }
    }
    return true;
}

bool Application::applySources(int windowIndex, int mode, int audioIndex, int key, int chatIndex, int chatVolume)
{
    if (chatIndex < 0 || chatIndex > m_windows.size() || (chatIndex && mode != 1)
        || chatVolume < 0 || chatVolume > 100) return false;
    if (windowIndex < 0 || windowIndex > m_windows.size() || mode < 0 || mode > 2
        || (mode && (audioIndex < 1 || audioIndex > m_windows.size()))
        || key < 0 || key >= int(std::size(talkKeys))) return false;
    const auto window = windowIndex ? m_windows.at(windowIndex - 1) : AppWindow{};
    const auto audio = mode ? m_windows.at(audioIndex - 1) : AppWindow{};
    const auto chat = chatIndex ? m_windows.at(chatIndex - 1) : AppWindow{};
    if (chatIndex && (!chat.valid() || !disjointSources(audio.pid, chat.pid))) return false;
    if ((windowIndex && !window.valid()) || (mode && !audio.valid())) return false;
    const auto previous = m_settings.settings();
    auto next = previous;
    next.video.backend = windowIndex ? CaptureBackend::Wgc : CaptureBackend::Dxgi;
    next.video.windowPath = window.path;
    next.audio.processMode = mode;
    next.audio.processPath = audio.path;
    next.audio.chatPath = chat.path;
    next.audio.chatVolume = chatVolume;
    next.audio.talkKeyIndex = key;
    const bool restart = previous.video.backend != next.video.backend || window.handle != m_windowTarget.handle
        || previous.audio.processMode != mode || audio.handle != m_audioTarget.handle
        || chat.handle != m_chatTarget.handle || previous.audio.chatPath != chat.path
        || (chatIndex && previous.audio.chatVolume != chatVolume);
    m_settings.setSettings(next);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    m_windowTarget = window;
    m_audioTarget = audio;
    m_chatTarget = chat;
    const bool active = replayActive();
    bool ok = true;
    // On failure never silently restart the previous, wider source.
    if (active && restart) ok = restartRecording();
#ifdef DR_HAS_ENCODING
    else if (active) m_replay->setTalkKey(talkVirtualKey(key));
#endif
    emit sourcesChanged();
    emit audioSettingsChanged();
    emit videoSettingsChanged();
    emit replayStatsChanged();
    return ok;
}

bool Application::selectGame()
{
    const auto& s = m_settings.settings();
    GameProfile selected;
    DWORD pid = 0;
    if (!s.games.isEmpty()) {
        const bool pinned = s.video.backend == CaptureBackend::Wgc;
        DWORD foreground = 0;
        if (!pinned) GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
        const auto path = pinned ? s.video.windowPath : processFile(foreground);
        for (const auto& game : s.games) {
            if (sameFile(path, game.path)) {
                selected = game;
                pid = pinned ? m_windowTarget.pid : foreground;
                break;
            }
        }
        // Alt-Tab to an unrelated program must not flush the game's history.
        if (!pinned && selected.path.isEmpty() && m_gamePid
            && sameFile(processFile(m_gamePid), m_runningGame.path)) {
            for (const auto& game : s.games) {
                if (sameFile(game.path, m_runningGame.path)) { selected = game; pid = m_gamePid; break; }
            }
        }
    }
    m_gamePid = pid;
    if (selected == m_runningGame) return false;
    m_runningGame = selected;
    emit sourcesChanged();
    return true;
}

bool Application::updateGames(const AppSettings& next)
{
    const auto previous = m_settings.settings();
    m_settings.setSettings(next);
    if (!m_settings.save()) { m_settings.setSettings(previous); return false; }
    const bool ok = !selectGame() || !replayActive() || restartRecording();
    emit sourcesChanged();
    emit replayStatsChanged();
    return ok;
}

bool Application::saveGame(int index, int fps, int bitrate, int profile)
{
    if (index < 0 || index >= m_windows.size() || !m_windows[index].valid()
        || (fps != 30 && fps != 45 && fps != 60) || bitrate < 1 || bitrate > 200
        || profile < 0 || profile > 2) return false;
    auto next = m_settings.settings();
    GameProfile game{m_windows[index].path, fps, bitrate, profileName(PerformanceProfile(profile))};
    for (auto& old : next.games) {
        if (sameFile(old.path, game.path)) { old = game; return updateGames(next); }
    }
    if (next.games.size() >= 128) return false;
    next.games.append(game);
    return updateGames(next);
}

bool Application::removeGame(int index)
{
    auto next = m_settings.settings();
    if (index < 0 || index >= next.games.size()) return false;
    next.games.removeAt(index);
    return updateGames(next);
}
}
