#pragma once
#include <QWinEventNotifier>
#include <windows.h>
#include <memory>

namespace dr {
// One recorder owns the session's global hotkeys. A second foreground launch
// wakes the tray window without opening a second pair of WASAPI clients.
class RecorderInstance {
public:
    explicit RecorderInstance(const wchar_t* name) {
        m_event = CreateEventW(nullptr, FALSE, FALSE, name);
        m_owner = m_event && GetLastError() != ERROR_ALREADY_EXISTS;
    }
    RecorderInstance(const RecorderInstance&) = delete;
    RecorderInstance& operator=(const RecorderInstance&) = delete;
    ~RecorderInstance() {
        m_listener.reset();
        if (m_event) CloseHandle(m_event);
    }
    bool valid() const { return m_event != nullptr; }
    bool owner() const { return m_owner; }
    bool activate() const { return m_event && SetEvent(m_event); }
    template<class Callback> void listen(QObject* context, Callback callback) {
        m_listener = std::make_unique<QWinEventNotifier>(m_event);
        QObject::connect(m_listener.get(), &QWinEventNotifier::activated, context, callback);
    }
private:
    HANDLE m_event = nullptr;
    bool m_owner = false;
    std::unique_ptr<QWinEventNotifier> m_listener;
};
}
