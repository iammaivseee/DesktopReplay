#include "app/GlobalHotkey.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QKeySequence>
#include <QMetaObject>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dr {
namespace {

#ifdef Q_OS_WIN
UINT toVirtualKey(int key)
{
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return static_cast<UINT>('A' + (key - Qt::Key_A));
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        return static_cast<UINT>('0' + (key - Qt::Key_0));
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        return static_cast<UINT>(VK_F1 + (key - Qt::Key_F1));
    }

    switch (key) {
    case Qt::Key_Print:
        return VK_SNAPSHOT;
    case Qt::Key_Insert:
        return VK_INSERT;
    case Qt::Key_Delete:
        return VK_DELETE;
    case Qt::Key_Home:
        return VK_HOME;
    case Qt::Key_End:
        return VK_END;
    case Qt::Key_PageUp:
        return VK_PRIOR;
    case Qt::Key_PageDown:
        return VK_NEXT;
    case Qt::Key_Space:
        return VK_SPACE;
    case Qt::Key_Pause:
        return VK_PAUSE;
    default:
        return 0;
    }
}

// Modifier bits without MOD_NOREPEAT; the hook compares them directly, while
// RegisterHotKey adds MOD_NOREPEAT separately.
UINT modifierBits(Qt::KeyboardModifiers modifiers)
{
    UINT native = 0;
    if (modifiers.testFlag(Qt::AltModifier)) {
        native |= MOD_ALT;
    }
    if (modifiers.testFlag(Qt::ControlModifier)) {
        native |= MOD_CONTROL;
    }
    if (modifiers.testFlag(Qt::ShiftModifier)) {
        native |= MOD_SHIFT;
    }
    if (modifiers.testFlag(Qt::MetaModifier)) {
        native |= MOD_WIN;
    }
    return native;
}

UINT activeModifierBits()
{
    UINT native = 0;
    if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) {
        native |= MOD_ALT;
    }
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) {
        native |= MOD_CONTROL;
    }
    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) {
        native |= MOD_SHIFT;
    }
    if (((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0) {
        native |= MOD_WIN;
    }
    return native;
}

GlobalHotkey* g_hookOwner = nullptr;

LRESULT CALLBACK keyboardHookProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && g_hookOwner != nullptr) {
        auto* info = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
            g_hookOwner->handleHookKey(info->vkCode, true);
        } else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
            g_hookOwner->handleHookKey(info->vkCode, false);
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}
#endif

}  // namespace

GlobalHotkey::GlobalHotkey(QObject* parent)
    : QObject(parent)
{
#ifdef Q_OS_WIN
    if (QCoreApplication::instance() != nullptr) {
        QCoreApplication::instance()->installNativeEventFilter(this);
    }
#endif
}

GlobalHotkey::~GlobalHotkey()
{
#ifdef Q_OS_WIN
    unregisterAll();
    if (QCoreApplication::instance() != nullptr) {
        QCoreApplication::instance()->removeNativeEventFilter(this);
    }
#endif
}

QString GlobalHotkey::normalizedSequence(const QString& sequence)
{
    const QKeySequence chord(sequence.trimmed(), QKeySequence::PortableText);
    if (chord.count() != 1 || chord[0].key() == Qt::Key_unknown) {
        return {};
    }
#ifdef Q_OS_WIN
    if (toVirtualKey(chord[0].key()) == 0
        || modifierBits(chord[0].keyboardModifiers()) == 0) {
        return {};
    }
#endif
    return chord.toString(QKeySequence::PortableText);
}

bool GlobalHotkey::isActive(int id) const
{
    if (m_registeredIds.contains(id)) return true;
    for (const auto& binding : m_hookBindings) {
        if (binding.id == id && m_keyboardHook != nullptr) return true;
    }
    return false;
}

bool GlobalHotkey::registerHotkey(int id, const QString& sequence, bool allowFallback)
{
    m_lastError.clear();
#ifdef Q_OS_WIN
    const QKeySequence chord(normalizedSequence(sequence), QKeySequence::PortableText);
    if (chord.isEmpty() || isActive(id)) {
        m_lastError = tr("Invalid shortcut or duplicate registration: %1").arg(sequence);
        return false;
    }

    const QKeyCombination combination = chord[0];
    const UINT virtualKey = toVirtualKey(combination.key());
    if (virtualKey == 0) {
        return false;
    }

    const UINT modifiers = modifierBits(combination.keyboardModifiers());
    if (RegisterHotKey(nullptr, id, modifiers | MOD_NOREPEAT, virtualKey)) {
        m_registeredIds.append(id);
        return true;
    }

    const DWORD error = GetLastError();
    m_lastError = tr("Shortcut %1 could not be registered (Windows error %2). It may be in use by another application.")
                      .arg(sequence).arg(error);
    if (!allowFallback || error != ERROR_HOTKEY_ALREADY_REGISTERED) return false;
    // Another process (commonly a GPU overlay) may already own the chord.
    // A low-level keyboard hook still sees the key and lets DesktopReplay
    // react without stealing the combination from that process.
    qWarning("RegisterHotKey failed for '%s' (error %lu); using keyboard hook",
             sequence.toUtf8().constData(), static_cast<unsigned long>(GetLastError()));
    m_hookBindings.append({id, virtualKey, modifiers});
    installHookFallback();
    if (m_keyboardHook != nullptr) {
        m_lastError += tr(" Compatibility hook enabled; both applications may respond. Choose another shortcut to avoid the conflict.");
    } else {
        m_hookBindings.removeLast();
    }
    return m_keyboardHook != nullptr;
#else
    Q_UNUSED(id);
    Q_UNUSED(sequence);
    return false;
#endif
}

void GlobalHotkey::unregisterAll()
{
    ++m_generation;
#ifdef Q_OS_WIN
    for (const int id : m_registeredIds) {
        UnregisterHotKey(nullptr, id);
    }
    if (m_keyboardHook != nullptr) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_keyboardHook));
        m_keyboardHook = nullptr;
        g_hookOwner = nullptr;
    }
#endif
    m_registeredIds.clear();
    m_hookBindings.clear();
    m_pressedKeys.clear();
}

void GlobalHotkey::installHookFallback()
{
#ifdef Q_OS_WIN
    if (m_keyboardHook != nullptr) {
        return;
    }
    g_hookOwner = this;
    m_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardHookProc, GetModuleHandleW(nullptr), 0);
    if (m_keyboardHook == nullptr) {
        g_hookOwner = nullptr;
        qWarning("SetWindowsHookExW failed (error %lu)", static_cast<unsigned long>(GetLastError()));
    }
#endif
}

void GlobalHotkey::handleHookKey(unsigned int virtualKey, bool down)
{
#ifdef Q_OS_WIN
    if (!down) {
        m_pressedKeys.remove(virtualKey);
        return;
    }
    if (m_hookBindings.isEmpty() || m_pressedKeys.contains(virtualKey)) return;
    m_pressedKeys.insert(virtualKey);

    const UINT activeModifiers = activeModifierBits();
    for (const HookBinding& binding : m_hookBindings) {
        if (binding.virtualKey != virtualKey || binding.modifiers != activeModifiers) {
            continue;
        }
        const int id = binding.id;
        const quint64 generation = m_generation;
        // Never block the input pipeline with disk I/O from inside the hook.
        QMetaObject::invokeMethod(
            this, [this, id, generation]() {
                if (generation == m_generation && isActive(id)) emit activated(id);
            }, Qt::QueuedConnection);
        break;
    }
#else
    Q_UNUSED(virtualKey);
    Q_UNUSED(down);
#endif
}

bool GlobalHotkey::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
        auto* native = static_cast<MSG*>(message);
        if (native != nullptr && native->message == WM_HOTKEY) {
            const int id = static_cast<int>(native->wParam);
            if (m_registeredIds.contains(id)) {
                emit activated(id);
                if (result != nullptr) {
                    *result = 0;
                }
                return true;
            }
        }
    }
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
    Q_UNUSED(result);
#endif
    return false;
}

}  // namespace dr
