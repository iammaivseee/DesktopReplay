#include "capture/AppWindow.hpp"
#include <QFileInfo>
#include <QDir>
#include <dwmapi.h>
#include <algorithm>

namespace dr {
QString processFile(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t file[32768];
    DWORD length = DWORD(std::size(file));
    const bool ok = QueryFullProcessImageNameW(process, 0, file, &length);
    CloseHandle(process);
    return ok ? QDir::fromNativeSeparators(QString::fromWCharArray(file, length)) : QString();
}

bool AppWindow::valid() const
{
    DWORD current = 0;
    return handle && GetWindowThreadProcessId(handle, &current) && pid && current == pid
        && !path.isEmpty() && path.compare(processFile(pid), Qt::CaseInsensitive) == 0;
}

QString AppWindow::label() const
{
    return QFileInfo(path).fileName() + QStringLiteral("  ·  ") + caption.left(96);
}

QList<AppWindow> appWindows()
{
    QList<AppWindow> entries;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (!IsWindowVisible(window) || window == GetShellWindow()
            || (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
        DWORD pid = 0, cloaked = 0;
        GetWindowThreadProcessId(window, &pid);
        if (!pid || pid == GetCurrentProcessId()) return TRUE;
        DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        wchar_t title[512]{};
        if (cloaked || !GetWindowTextW(window, title, int(std::size(title)))) return TRUE;
        const QString file = processFile(pid);
        if (!file.isEmpty()) reinterpret_cast<QList<AppWindow>*>(data)->append(
            AppWindow{window, pid, file, QString::fromWCharArray(title)});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&entries));
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return a.label().compare(b.label(), Qt::CaseInsensitive) < 0;
    });
    return entries;
}

AppWindow findWindow(const QList<AppWindow>& windows, const QString& path, HWND preferred)
{
    // Never switch to a different document of a multi-window app silently.
    AppWindow found;
    if (path.isEmpty()) return found;
    for (const auto& w : windows) {
        if (path.compare(w.path, Qt::CaseInsensitive) != 0) continue;
        if (preferred) {
            if (preferred == w.handle) return w;
            continue;
        }
        if (found.handle) return {};
        found = w;
    }
    return found;
}
}
