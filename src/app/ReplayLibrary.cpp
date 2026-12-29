#include "app/ReplayLibrary.hpp"
#include <QDir>
#include <QSettings>
#include <QDirIterator>
#include <algorithm>
#include <QCoreApplication>
#include <QTimer>
#include <QMediaPlayer>
#include <QVideoFrame>
#include <QVideoSink>
#include <QBuffer>
#include "app/MediaTool.hpp"
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QUrl>
#ifdef DR_HAS_ENCODING
#include "replay/ClipTrimmer.hpp"
#include "replay/ReplayDiskSpace.hpp"
#include "replay/ReplayNaming.hpp"
#endif

namespace dr {
ReplayLibrary::~ReplayLibrary()
{
    ++m_generation;
    m_indexer.clear();
    m_indexer.waitForDone();
    cancelPoster();
    cancel();
    if (m_worker.joinable()) m_worker.join();
}

bool ReplayLibrary::openEditor(const QString& name, int ms, int tracks)
{
    const auto path = resolve(name);
    if (path.isEmpty() || !m_editor.open(path, ms, tracks, m_reserve))
        return reject(tr("Check the selected file and time range."));
    return true;
}

QString ReplayLibrary::pausedFrame(QObject* object) const
{
    // A paused Qt VideoOutput can lose its texture on layout or backend changes.
    // Reuse the sink's decoded image once after a seek, never in the play loop.
    auto* player = qobject_cast<QMediaPlayer*>(object);
    if (!player || player->isPlaying() || !player->videoSink()) return {};
    const auto frame = player->videoSink()->videoFrame();
    if (!frame.isValid()) return {};
    auto image = frame.toImage();
    if (image.width() > 1280 || image.height() > 720)
        image = image.scaled(1280,720,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    QBuffer jpeg;
    if (image.isNull() || !jpeg.open(QIODevice::WriteOnly) || !image.save(&jpeg,"JPEG",90)) return {};
    return "data:image/jpeg;base64," + QString::fromLatin1(jpeg.data().toBase64());
}

void ReplayLibrary::cancelPoster()
{
    if (m_step) {
        auto* p = std::exchange(m_step, nullptr);
        p->kill();
        p->deleteLater();
    }
    if (!m_poster) return;
    auto* old = std::exchange(m_poster, nullptr);
    old->kill();
    old->deleteLater();
}

void ReplayLibrary::findAnchor(const QString& name, qint64 at)
{
    if (m_anchor) {
        m_anchor->kill();
        m_anchor->deleteLater();
        m_anchor = nullptr;
    }
    const auto path = resolve(name);
    if (at <= 0 || path.isEmpty()) return;
    auto* p = m_anchor = mediaTool(this, "ffprobe.exe");
    connect(p, &QProcess::finished, this, [this,p,name,at] {
        if (m_anchor != p) return;
        m_anchor = nullptr;
        p->deleteLater();
        for (const auto& line : p->readAllStandardOutput().split('\n')) {
            if (!line.contains('K')) continue;
            bool ok = false;
            const auto time = line.split(',').first().toDouble(&ok);
            if (ok && time >= 0 && time <= at/1000. + 0.05)
                emit anchorFound(name,at,qRound64(time*1000));
            break;
        }
    });
    QTimer::singleShot(5000, p, &QProcess::kill);
    p->setArguments({"-v","error","-protocol_whitelist","file","-select_streams","v:0",
        "-read_intervals",QString::number(at/1000.,'f',3)+"%+#4","-show_entries","packet=pts_time,flags",
        "-of","csv=p=0",path});
    p->start();
}

void ReplayLibrary::stepFrame(const QString& name, qint64 at, bool forward)
{
    const auto path = resolve(name);
    if (path.isEmpty() || at < 0 || m_step) return;
    cancelPoster();
    auto* p = m_step = mediaTool(this, "ffprobe.exe");
    auto done = [this, p, name, at, forward] {
        if (p != m_step) return;
        m_step = nullptr;
        p->deleteLater();
        qint64 best = -1;
        for (const auto& line : p->readAllStandardOutput().split('\n')) {
            bool valid = false;
            const auto time = line.trimmed().toDouble(&valid);
            if (!valid || time < 0 || time > 86400) continue;
            const qint64 ms = qRound64(time * 1000);
            if (forward ? (ms > at && (best < 0 || ms < best)) : (ms < at && ms > best))
                best = ms;
        }
        if (best >= 0) emit frameAt(name, best);
    };
    connect(p, &QProcess::finished, this, done);
    connect(p, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) done();
    });
    QTimer::singleShot(5000, p, &QProcess::kill);
    const auto interval = QString::number(std::max<qint64>(0, at - 1000)/1000.0, 'f', 3)
        + "%" + QString::number((at + 3000)/1000.0, 'f', 3);
    p->setArguments({"-v","error","-protocol_whitelist","file","-select_streams","v:0",
        "-read_intervals",interval,"-show_entries","packet=pts_time","-of","csv=p=0",path});
    p->start();
}

void ReplayLibrary::poster(const QString& name)
{
    cancelPoster();
    const auto path = resolve(name);
    if (path.isEmpty()) { emit posterReady(name, {}); return; }
    extractPoster(path, true);
}

void ReplayLibrary::extractPoster(const QString& path, bool skipBlack)
{
    auto* p = m_poster = mediaTool(this);
    auto finish = [this, p, path, skipBlack] {
        if (m_poster != p) return;
        m_poster = nullptr;
        p->deleteLater();
        const auto data = p->readAllStandardOutput();
        if (data.isEmpty() && skipBlack && p->exitStatus() == QProcess::NormalExit)
            return extractPoster(path, false);
        emit posterReady(QFileInfo(path).fileName(), data.isEmpty() ? QString()
            : QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(data.toBase64()));
    };
    connect(p, &QProcess::finished, this, finish);
    connect(p, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) finish();
    });
    QTimer::singleShot(10000, p, &QProcess::kill);
    QString vf = "scale=960:540:force_original_aspect_ratio=decrease:force_divisible_by=2:out_range=full,format=yuvj420p";
    if (skipBlack) vf += ",blackframe=amount=0:threshold=28,metadata=mode=select:key=lavfi.blackframe.pblack:value=98:function=less";
    p->setArguments({"-nostdin","-v","error","-threads","2","-filter_threads","1","-protocol_whitelist","file",
        "-t","1","-i",path,"-map","0:v:0","-an","-vf",vf,"-frames:v","1","-q:v","3","-threads","1",
        "-c:v","mjpeg","-f","image2pipe","pipe:1"});
    p->start();
}

void ReplayLibrary::setDirectory(const QString& path)
{
    if (path == m_path) return;
    ++m_generation;
    m_indexer.clear();
    m_path = path;
    m_sequence.setRoot(path);
    m_root.clear();
    m_favorites = QSettings("DesktopReplay","Gallery").value("favorites").toStringList();
    m_clips.clear();
    m_files.clear();
    emit changed();
}

QString ReplayLibrary::favoriteKey(const QString& name) const
{
    const auto file = m_files.value(name);
    return file.absoluteFilePath() + "|" + QString::number(file.size()) + "|" +
        QString::number(file.lastModified().toMSecsSinceEpoch());
}

bool ReplayLibrary::favorite(const QString& name) const
{
    return m_files.contains(name) && m_favorites.contains(favoriteKey(name));
}

void ReplayLibrary::toggleFavorite(const QString& name)
{
    if (resolve(name).isEmpty()) return;
    const auto key = favoriteKey(name);
    if (!m_favorites.removeAll(key)) m_favorites.append(key);
    QSettings("DesktopReplay","Gallery").setValue("favorites",m_favorites);
    emit changed();
}

QVariantList ReplayLibrary::search(const QString& query, bool starred, int limit) const
{
    QVariantList result;
    const auto term = query.trimmed();
    for (const auto& clip : m_clips) {
        const auto name = clip.toMap().value("name").toString();
        if (name.contains(term, Qt::CaseInsensitive) && (!starred || favorite(name))) {
            result.append(clip);
            if (result.size() >= limit) break;
        }
    }
    return result;
}

void ReplayLibrary::refresh()
{
    const auto generation = ++m_generation;
    m_indexer.clear();
    m_indexer.setMaxThreadCount(1);
    const auto root = m_path.isEmpty() ? QString() : QDir(m_path).canonicalPath();
    m_sequence.setRoot(root);
    if (root != m_root) {
        m_root = root;
        m_files.clear();
        m_clips.clear();
    }
    if (root.isEmpty()) { emit changed(); return; }
    const QStringList filters{"*.mp4", "*.mkv"};
    const auto flags = QDir::Files | QDir::Readable | QDir::NoSymLinks;
    auto read = [this,generation,root,filters,flags](bool background) {
        QDirIterator it(root, filters, flags);
        QHash<QString,QFileInfo> files;
        QVariantList clips;
        const QLocale locale;
        int scanned = 0;
        while (it.hasNext()) {
            if (generation != m_generation) return true;
            if (!background && ++scanned > 64) return false;
            const auto file = it.nextFileInfo();
            if (file.size() <= 0 || file.isJunction() || file.isSymLink()) continue;
            const auto time = file.lastModified();
            files.insert(file.fileName(), file);
            clips.append(QVariantMap{
                {"name", file.fileName()}, {"base", file.completeBaseName()},
                {"hasProject", QFileInfo::exists(file.absoluteFilePath()+".desktopreplay.json")},
                {"url", QUrl::fromLocalFile(file.absoluteFilePath())},
                {"size", locale.formattedDataSize(file.size(), 1)},
                {"date", time.toString("dd.MM.yyyy  HH:mm")}, {"stamp", time.toMSecsSinceEpoch()}});
            if (background && clips.size() == 64) {
                QMetaObject::invokeMethod(this,[this,generation,files,clips] {
                    if (generation != m_generation || !m_clips.isEmpty()) return;
                    m_files = files;
                    m_clips = clips;
                    emit changed();
                },Qt::QueuedConnection);
            }
        }
        if (generation != m_generation) return true;
        std::stable_sort(clips.begin(), clips.end(), [](const QVariant& a, const QVariant& b) {
            const auto x = a.toMap(), y = b.toMap();
            const auto t = x.value("stamp").toLongLong(), u = y.value("stamp").toLongLong();
            return t == u ? x.value("name").toString() < y.value("name").toString() : t > u;
        });
        auto finish = [this,generation,files=std::move(files),clips=std::move(clips)]() mutable {
            if (generation != m_generation) return;
            m_files = std::move(files);
            m_clips = std::move(clips);
            emit changed();
        };
        if (background) QMetaObject::invokeMethod(this,std::move(finish),Qt::QueuedConnection);
        else finish();
        return true;
    };
    if (!read(false)) m_indexer.start([read] { read(true); }, -1);
}

QString ReplayLibrary::resolve(const QString& name) const
{
    // Reject stale selections, arbitrary paths and reparse points.
    if (m_progress >= 0 || !m_files.contains(name) || m_root != QDir(m_path).canonicalPath()) return {};
    const auto& listed = m_files.constFind(name).value();
    const QFileInfo file(listed.absoluteFilePath());
    if (!file.isFile() || file.isSymLink() || file.isJunction() || file.canonicalPath() != m_root
        || file.size() != listed.size() || file.lastModified() != listed.lastModified()) return {};
    return file.absoluteFilePath();
}

bool ReplayLibrary::reject(const QString& text)
{
    emit notice(text, false);
    return false;
}

bool ReplayLibrary::renameClip(const QString& name, const QString& base)
{
    const QString path = resolve(name);
    if (path.isEmpty()) return reject(tr("The file changed or is busy. Refresh the list."));
    static const QRegularExpression invalid(QStringLiteral(R"re([<>:"/\\|?*\x00-\x1F]|[. ]$|^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$))re"),
        QRegularExpression::CaseInsensitiveOption);
    if (base.isEmpty() || base.size() > 180 || base != base.trimmed() || invalid.match(base).hasMatch())
        return reject(tr("Enter a valid Windows file name without the extension."));
    const auto target = QDir(m_root).filePath(base + "." + QFileInfo(path).suffix());
    if (target == path) return true;
    bool retained = false;
    if (QFileInfo::exists(target + ".part") || !Timeline::renameSource(path,target,retained))
        return reject(tr("Cannot rename the recording and project. Check for name conflicts, invalid projects or open files."));
    const auto previousKey = favoriteKey(name);
    if (m_favorites.removeAll(previousKey)) {
        const QFileInfo renamed(target);
        m_favorites.append(renamed.absoluteFilePath()+"|"+QString::number(renamed.size())+"|"+
            QString::number(renamed.lastModified().toMSecsSinceEpoch()));
        QSettings("DesktopReplay","Gallery").setValue("favorites",m_favorites);
    }
    refresh();
    emit notice(retained ? tr("Renamed. The old project copy is still in the folder.") : tr("File renamed"), true);
    return true;
}

bool ReplayLibrary::trashClip(const QString& name)
{
    const auto path = resolve(name);
    if (path.isEmpty() || !QFile::moveToTrash(path))
        return reject(tr("Cannot move this file to the Recycle Bin. Refresh the list or close other players."));
    refresh();
    emit notice(tr("Moved to the Recycle Bin"), true);
    return true;
}

void ReplayLibrary::cancel()
{
    if (m_worker.joinable()) m_worker.request_stop();
}

bool ReplayLibrary::trim(const QString& name, qint64 fromMs, qint64 toMs)
{
#ifdef DR_HAS_ENCODING
    const auto path = resolve(name);
    if (path.isEmpty() || fromMs < 0 || toMs <= fromMs)
        return reject(tr("Check the selected file and time range."));
    const auto free = replayAvailableBytes(m_root);
    if (insufficientReplaySpace(free, m_reserve + 1024 * 1024))
        return reject(replayInsufficientSpaceMessage(free, m_reserve + 1024 * 1024));
    const QFileInfo info(path);
    const auto out = uniqueReplayPath(m_root, info.completeBaseName().left(160) + "_clip", info.suffix());
    m_progress = 0;
    emit progressChanged();
    m_worker = std::jthread([this, path, out, reserve = m_reserve](std::stop_token token, qint64 first, qint64 last) {
        const auto result = trimReplay(path, out, first, last, token, [this](int value) {
            QMetaObject::invokeMethod(this, [this, value] {
                m_progress = value;
                emit progressChanged();
            }, Qt::QueuedConnection);
        }, reserve);
        QMetaObject::invokeMethod(this, [this, result, out, cancelled = token.stop_requested()] {
            m_progress = -1;
            emit progressChanged();
            if (result.saved) {
                refresh();
                emit notice(tr("Copy saved from %1 s · %2").arg(result.startMs / 1000.0, 0, 'f', 2)
                            .arg(QFileInfo(out).fileName()), true);
            } else if (result.outOfSpace) {
                emit notice(tr("Not enough space for the copy and the disk reserve. Free up space and try again."), false);
            } else emit notice(cancelled ? tr("Trim cancelled") : tr("Cannot trim this video. Check the file format and free space."), false);
        }, Qt::QueuedConnection);
    }, fromMs, toMs);
    return true;
#else
    return reject(tr("Trimming is unavailable in this build."));
#endif
}
}
