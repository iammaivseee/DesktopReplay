#pragma once
#include <QString>
#include <QList>
#include <windows.h>

namespace dr {
struct AppWindow {
    HWND handle = nullptr;
    DWORD pid = 0;
    QString path;
    QString caption;
    bool valid() const;
    QString label() const;
};

QList<AppWindow> appWindows();
QString processFile(DWORD pid);
AppWindow findWindow(const QList<AppWindow>& windows, const QString& path, HWND preferred = nullptr);
}
