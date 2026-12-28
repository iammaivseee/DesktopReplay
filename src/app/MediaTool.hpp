#pragma once
#include <QCoreApplication>
#include <QProcess>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace dr {
inline QProcess* mediaTool(QObject* parent, const QString& exe = "ffmpeg.exe")
{
    auto* job = new QProcess(parent);
    job->setProgram(QCoreApplication::applicationDirPath() + "/" + exe);
#ifdef Q_OS_WIN
    job->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS;
    });
#endif
    job->setStandardErrorFile(QProcess::nullDevice());
    return job;
}
}
