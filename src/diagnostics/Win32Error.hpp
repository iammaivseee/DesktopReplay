#pragma once

#include <QString>
#include <QtGlobal>

#include <windows.h>

namespace dr {

// Human-readable Win32/HRESULT text for logs and error reporting.
inline QString win32ErrorText(HRESULT result)
{
    wchar_t* buffer = nullptr;
    const DWORD length = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
                                              | FORMAT_MESSAGE_IGNORE_INSERTS,
                                          nullptr, static_cast<DWORD>(result),
                                          MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                          reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);

    QString text;
    if (length != 0 && buffer != nullptr) {
        text = QString::fromWCharArray(buffer, static_cast<int>(length)).trimmed();
    } else {
        text = QStringLiteral("unknown error");
    }
    if (buffer != nullptr) {
        ::LocalFree(buffer);
    }

    return QStringLiteral("0x%1: %2")
        .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'))
        .arg(text);
}

}  // namespace dr
