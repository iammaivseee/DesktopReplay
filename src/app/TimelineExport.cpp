#include "app/Timeline.hpp"
#include "app/MediaTool.hpp"
#include <QDateTime>
#include <QDir>
#include <QStorageInfo>
#include <QTimer>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace dr {
void Timeline::setCapturePressure(bool limited)
{
    m_capturePressure = limited;
#ifdef Q_OS_WIN
    if (!m_job || m_job->state()!=QProcess::Running || m_job->property("preview").toBool()
        || m_job->property("limited").toBool()==limited) return;
    if (HANDLE job=OpenProcess(PROCESS_SET_INFORMATION,FALSE,DWORD(m_job->processId()))) {
        if (SetPriorityClass(job,limited ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS))
            m_job->setProperty("limited",limited);
        CloseHandle(job);
    }
#endif
}

namespace {
QString seconds(int milliseconds) { return QString::number(milliseconds/1000., 'f', 3); }

// Only bounded integers from a validated project enter the graph. Media paths
// are separate arguments and never interpreted as filter syntax.
QString intervals(const QVariantList& cuts, int target, bool shift = false)
{
    QStringList terms;
    for (const auto& entry : cuts) {
        const auto cut = entry.toMap();
        if (cut["target"].toInt() != target) continue;
        const int a = cut["a"].toInt(), b = cut["b"].toInt();
        terms << (shift ? QString("%1*gte(PTS*TB,%2)").arg(seconds(b-a), seconds(b))
                        : QString("gte(t,%1)*lt(t,%2)").arg(seconds(a), seconds(b)));
    }
    return terms.join('+');
}
}

QStringList Timeline::arguments(bool preview, bool mix, bool mkv, int solo) const
{
    const auto edit = state();
    const auto cuts = edit["cuts"].toList(), gains = edit["gains"].toList(), mutes = edit["mutes"].toList();
    const auto remove = intervals(cuts, -1), blackout = intervals(cuts, -2);
    const bool renderVideo = !remove.isEmpty() || !blackout.isEmpty() || preview;
    const auto fades = edit.value("fades").toList();
    const int fadeIn = std::min(length(),fades.value(0).toInt());
    const int fadeOut = std::min(length(),fades.value(1).toInt());
    const bool combine = mix && m_count > 1 && solo < 0;
    QStringList graph, maps, codecs;
    if (renderVideo) {
        QStringList vf{"settb=AVTB","setpts=PTS-STARTPTS"};
        if (!blackout.isEmpty()) vf << "drawbox=color=black:t=fill:enable='" + blackout + "'";
        if (!remove.isEmpty()) {
            vf << "select='not(" + remove + ")'" << "setpts='PTS-(" + intervals(cuts,-1,true) + ")/TB'";
        }
        if (preview) vf << "scale=w='min(iw,960)':h='min(ih,540)':force_original_aspect_ratio=decrease:force_divisible_by=2";
        vf << "format=yuv420p";
        graph << "[0:v:0]" + vf.join(',') + "[v]";
        maps << "-map" << "[v]";
        codecs << "-c:v" << "libx264" << "-preset" << (preview ? "ultrafast" : "veryfast")
               << "-crf" << (preview ? "24" : "18") << "-threads:v" << "2" << "-fps_mode:v" << "vfr";
    } else {
        maps << "-map" << "0:v:0";
        codecs << "-c:v" << "copy";
    }

    QStringList inputs;
    int output = 0;
    for (int i = 0; i < m_count; ++i) {
        if (solo >= 0 && solo != i) continue;
        const int gain = mutes[i].toBool() ? 0 : gains[i].toInt();
        const auto silence = intervals(cuts,i);
        const bool changed = combine || fadeIn || fadeOut || !remove.isEmpty() || !silence.isEmpty() || gain != 100;
        QString stream = "0:a:" + QString::number(i);
        if (changed) {
            QStringList af{"aresample=48000:async=1:first_pts=0"};
            if (!silence.isEmpty() || !remove.isEmpty()) {
                // A millisecond per block avoids snapping edits to AAC packet boundaries.
                af << "asetnsamples=n=48:p=0";
                if (!silence.isEmpty()) af << "volume=0:enable='" + silence + "'";
                if (!remove.isEmpty()) af << "aselect='not(" + remove + ")'" << "asetpts=N/SR/TB";
                af << "asetnsamples=n=1024:p=0";
            }
            if (fadeIn) af << "afade=t=in:st=0:d=" + seconds(fadeIn);
            if (fadeOut) af << "afade=t=out:st=" + seconds(length()-fadeOut) + ":d=" + seconds(fadeOut);
            if (gain != 100) af << "volume=" + QString::number(gain/100.);
            const auto label = QString("[a%1]").arg(i);
            graph << "[" + stream + "]" + af.join(',') + label;
            stream = label;
        }
        if (combine) { inputs << stream; continue; }
        maps << "-map" << stream;
        codecs << QString("-c:a:%1").arg(output) << (changed ? "aac" : "copy");
        if (changed) codecs << QString("-b:a:%1").arg(output) << "192k";
        if (!m_names.value(i).isEmpty()) {
            const auto key = QString("-metadata:s:a:%1").arg(output);
            codecs << key << ("title=" + m_names[i]) << key << ("handler_name=" + m_names[i]);
        }
        ++output;
    }
    if (combine) {
        graph << inputs.join("") + QString("amix=inputs=%1:normalize=0:duration=longest,"
                                          "alimiter=limit=0.98:level=0:latency=1[mix]").arg(inputs.size());
        maps << "-map" << "[mix]";
        codecs << "-c:a" << "aac" << "-b:a" << "192k";
    }
    QStringList args{"-nostdin","-n","-v","error","-nostats","-progress","pipe:1","-threads","1",
                     "-filter_complex_threads","1","-protocol_whitelist","file","-i",m_file.absoluteFilePath()};
    if (!graph.isEmpty()) args << "-filter_complex" << graph.join(';');
    QStringList points;
    for (const auto& marker : m_markers) {
        const int at = marker.toInt();
        int shifted = at;
        for (const auto& value : cuts) {
            const auto cut = value.toMap();
            if (cut["target"].toInt()!=-1 || cut["a"].toInt()>at) continue;
            if (at < cut["b"].toInt()) { shifted=-1; break; }
            shifted-=cut["b"].toInt()-cut["a"].toInt();
        }
        if (shifted>=0) points << QString::number(shifted);
    }
    if (!m_markers.isEmpty())
        args << "-metadata" << (points.isEmpty() ? QString("comment=") : "comment=DesktopReplay/1,"+points.join(','));
    args << maps << codecs << "-t" << seconds(length()) << "-f" << (mkv ? "matroska" : "mp4");
    return args;
}

Timeline::Timeline(SpaceProbe probe) : m_freeBytes(std::move(probe))
{
    m_draftTimer.setSingleShot(true);
    m_draftTimer.setInterval(850);
    connect(&m_draftTimer,&QTimer::timeout,this,[this] { checkpoint(); });
    connect(this,&Timeline::changed,this,[this] {
        if (dirty()) m_draftTimer.start();
        else if (m_history.size() > 1) discardDraft();
    });
    if (!m_freeBytes) m_freeBytes = [](const QString& path) {
        return QStorageInfo(path).bytesAvailable();
    };
}

double Timeline::estimate() const
{
    return m_duration ? m_file.size() / 1048576. * length() / m_duration : 0.;
}

void Timeline::stopJob()
{
    if (!m_job) return;
    auto* job = std::exchange(m_job, nullptr);
    job->kill();
    job->waitForFinished(3000);
    job->deleteLater();
    m_temp.reset();
    m_progress = -1;
    emit progressChanged();
}

void Timeline::cancel()
{
    if (!m_job) return;
    stopJob();
}

bool Timeline::render(bool preview, bool mix, bool mkv, int solo)
{
    if (m_job || !current() || !valid(state()) || solo < -1 || solo >= m_count
        || (!preview && solo != -1)) return false;
    const auto folder = m_file.absolutePath();
    const auto free = m_freeBytes(folder);
    if (free >= 0 && (quint64(free) <= m_reserve ||
                      quint64(free) - m_reserve <= quint64(estimate()*1048576))) {
        emit rendered({}, preview, tr("Not enough space for export and the disk reserve. Free up space and try again."));
        return false;
    }
    m_temp = std::make_unique<QTemporaryDir>(folder + "/.dr-edit-XXXXXX");
    if (!m_temp->isValid()) {
        m_temp.reset();
        emit rendered({}, preview, tr("Cannot create a temporary file. Check folder permissions and free space."));
        return false;
    }
    const auto part = m_temp->filePath("render.part");
    const auto base = m_file.completeBaseName().left(128) + "_edit_"
        + QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss_zzz");
    const QString suffix = mkv ? ".mkv" : ".mp4";
    const auto out = preview ? m_temp->filePath("preview" + suffix) : folder + "/" + base + suffix;
    auto* p = m_job = mediaTool(this);
    p->setProperty("preview",preview);
    connect(p,&QProcess::started,this,[this,p] {
        if (p==m_job) setCapturePressure(m_capturePressure);
    });
    m_progress = 0;
    emit progressChanged();
    auto done = [this,p,part,out,preview,folder](bool ok) {
        if (p != m_job) return;
        m_job = nullptr;
        p->deleteLater();
        // A short render can finish before the first timer tick.
        const auto remaining = m_freeBytes(folder);
        const bool exhausted = p->property("reserveReached").toBool()
            || (remaining >= 0 && quint64(remaining) <= m_reserve);
        QString error;
        if (exhausted)
            error = tr("Not enough space for export and the disk reserve. Free up space and try again.");
        else if (!current())
            error = tr("The source changed. Reopen the recording before exporting.");
        else if (!ok || QFileInfo(part).size() <= 0)
            error = tr("Cannot export the recording. Check disk space and the source file.");
        else if (QFileInfo::exists(out) || !QFile::rename(part,out))
            error = tr("Cannot save the copy. Check folder permissions and try again.");
        const bool success = error.isEmpty();
        if (!preview || !success) m_temp.reset();
        m_progress = -1;
        emit progressChanged();
        emit rendered(success ? QUrl::fromLocalFile(out) : QUrl(), preview, error);
    };
    connect(p,&QProcess::finished,this,[done](int code,QProcess::ExitStatus exit) {
        done(code == 0 && exit == QProcess::NormalExit);
    });
    connect(p,&QProcess::errorOccurred,this,[done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) done(false);
    });
    connect(p,&QProcess::readyReadStandardOutput,this,[this,p,total=length()] {
        if (p != m_job) return;
        while (p->canReadLine()) {
            const auto line = p->readLine();
            if (!line.startsWith("out_time_us=")) continue;
            const auto pos = line.mid(12).trimmed().toLongLong();
            const int percent = qBound(0,int(pos / (10LL * total)),99);
            if (percent > m_progress) { m_progress = percent; emit progressChanged(); }
        }
    });
    auto* guard = new QTimer(p);
    connect(guard,&QTimer::timeout,this,[this,p,folder] {
        if (p != m_job) return;
        const auto bytes = m_freeBytes(folder);
        if (bytes >= 0 && quint64(bytes) <= m_reserve) {
            p->setProperty("reserveReached",true);
            p->kill();
        }
    });
    guard->start(1000);
    p->setArguments(arguments(preview,mix,mkv,solo) << part);
    p->start();
    return true;
}
}
