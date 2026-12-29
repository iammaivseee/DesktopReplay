#include "app/Timeline.hpp"
#include "app/MediaTool.hpp"
#include <QDateTime>
#include <QJsonDocument>
#include <QSaveFile>
#include <QFileDialog>
#include <QTemporaryFile>
#include <QDir>
#include <QTimer>
#include <QtEndian>
#include <algorithm>

namespace dr {
namespace {
constexpr int maxCuts = 96, bins = 1024;
int remaining(int duration, const QVariantList& cuts)
{
    for (const auto& item : cuts) {
        const auto cut = item.toMap();
        if (cut["target"].toInt() == -1) duration -= cut["b"].toInt() - cut["a"].toInt();
    }
    return duration;
}
bool number(const QVariant& v, int lo, int hi)
{
    bool ok = false;
    const auto n = v.toDouble(&ok);
    return ok && n >= lo && n <= hi && n == int(n);
}
}

Timeline::~Timeline() { close(); }

void Timeline::close()
{
    m_draftTimer.stop();
    stopJob();
    m_temp.reset();
    if (m_scan) {
        auto* p = std::exchange(m_scan, nullptr);
        p->kill();
        p->deleteLater();
    }
    m_strip.clear();
    m_waves.clear();
    m_names.clear();
    m_markers.clear();
    m_history.clear();
    m_saved.clear();
    m_file = {};
    m_index = -1;
    m_duration = m_count = 0;
}

bool Timeline::open(const QString& path, int duration, int count, quint64 reserve)
{
    if (duration < 1 || duration > 86400000 || count < 0 || count > 8) return false;
    close();
    m_file = QFileInfo(path);
    if (!m_file.isFile() || m_file.isSymLink()) return false;
    m_duration = duration;
    m_count = count;
    m_reserve = reserve;
    QVariantList gains, mutes;
    for (int i = 0; i < count; ++i) {
        m_names.append(QString());
        gains.append(100);
        mutes.append(false);
    }
    m_saved = {{"cuts", QVariantList{}}, {"splits", QVariantList{}}, {"gains", gains}, {"mutes", mutes}};
    push(m_saved);
    emit scanned();
    scan(-2);
    return true;
}

int Timeline::length() const { return remaining(m_duration, state()["cuts"].toList()); }

bool Timeline::valid(const QVariantMap& next) const
{
    const auto gains = next["gains"].toList(), mutes = next["mutes"].toList();
    const auto cuts = next["cuts"].toList(), splits = next["splits"].toList();
    if (next.contains("fades")) {
        const auto values = next.value("fades").toList();
        if (values.size() != 2 || !number(values[0],0,10000) || !number(values[1],0,10000)) return false;
    }
    if (!next.contains("cuts") || !next.contains("splits") || !next.contains("gains") || !next.contains("mutes")
        || next.size() != (next.contains("fades") ? 5 : 4) || gains.size() != m_count || mutes.size() != m_count
        || cuts.size() > maxCuts || splits.size() > maxCuts) return false;
    for (auto it = next.cbegin(); it != next.cend(); ++it)
        if (it->typeId() != QMetaType::QVariantList) return false;
    for (int i = 0; i < m_count; ++i)
        if (!number(gains[i], 0, 200) || mutes[i].typeId() != QMetaType::Bool) return false;
    int previous = 0;
    for (const auto& t : splits) {
        if (!number(t, previous + 1, m_duration - 1)) return false;
        previous = t.toInt();
    }
    QHash<int,int> ends;
    for (const auto& item : cuts) {
        const auto c = item.toMap();
        const int target = c["target"].toInt();
        if (c.size() != 3 || !number(c["target"], -2, m_count - 1)
            || !number(c["a"], ends.value(target), m_duration - 1)
            || !number(c["b"], c["a"].toInt() + 1, m_duration)) return false;
        ends[target] = c["b"].toInt();
    }
    return remaining(m_duration, cuts) > 0;
}

bool Timeline::push(const QVariantMap& next)
{
    if (!valid(next) || next == state()) return false;
    m_history.resize(m_index + 1);
    if (m_history.size() >= 64) m_history.removeFirst();
    m_history.append(next);
    m_index = int(m_history.size()) - 1;
    emit changed();
    return true;
}

void Timeline::undo() { if (canUndo()) { --m_index; emit changed(); } }
void Timeline::redo() { if (canRedo()) { ++m_index; emit changed(); } }

bool Timeline::keepRange(int first, int last)
{
    if (first < 0 || last > m_duration || first >= last || !state()["cuts"].toList().isEmpty()) return false;
    auto next = state();
    QVariantList cuts;
    if (first > 0) cuts.append(QVariantMap{{"target",-1},{"a",0},{"b",first}});
    if (last < m_duration) cuts.append(QVariantMap{{"target",-1},{"a",last},{"b",m_duration}});
    next["cuts"] = cuts;
    return cuts.isEmpty() || push(next);
}

bool Timeline::fades(int inMs, int outMs)
{
    auto next = state();
    if (inMs || outMs) next["fades"] = QVariantList{inMs,outMs};
    else next.remove("fades");
    return push(next);
}

bool Timeline::split(int ms)
{
    auto next = state();
    auto list = next["splits"].toList();
    list.append(ms);
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b){ return a.toInt() < b.toInt(); });
    next["splits"] = list;
    return push(next);
}

bool Timeline::cut(int target, int a, int b)
{
    // All coordinates refer to the unchanged source. Merge overlapping cuts on the same lane.
    if (a < 0 || b <= a || b > m_duration) return false;
    auto next = state();
    QVariantList list;
    const auto cuts = next["cuts"].toList();
    for (const auto& entry : cuts) {
        const auto c = entry.toMap();
        if (c["target"].toInt() == target && c["b"].toInt() >= a && c["a"].toInt() <= b) {
            a = qMin(a, c["a"].toInt());
            b = qMax(b, c["b"].toInt());
        } else list.append(entry);
    }
    list.append(QVariantMap{{"target", target}, {"a", a}, {"b", b}});
    std::sort(list.begin(), list.end(), [](const auto& x, const auto& y) {
        return x.toMap()["a"].toInt() < y.toMap()["a"].toInt();
    });
    next["cuts"] = list;
    return push(next);
}

void Timeline::audio(int track, int gain, bool muted)
{
    if (track < 0 || track >= m_count) return;
    auto next = state();
    auto gains = next["gains"].toList(), mutes = next["mutes"].toList();
    gains[track] = gain;
    mutes[track] = muted;
    next["gains"] = gains;
    next["mutes"] = mutes;
    push(next);
}

bool Timeline::current() const
{
    const QFileInfo f(m_file.absoluteFilePath());
    return f.isFile() && !f.isSymLink() && f.size() == m_file.size() && f.lastModified() == m_file.lastModified();
}

QVariantMap Timeline::identity() const
{
    return {{"version", 1}, {"name", m_file.fileName()}, {"bytes", m_file.size()},
            {"modified", m_file.lastModified().toMSecsSinceEpoch()}, {"duration", m_duration}, {"tracks", m_count}};
}

namespace {
const QString projectSuffix = QStringLiteral(".desktopreplay.json");
QByteArray projectBytes(const QString& path)
{
    QFile f(path);
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.isJunction() || !f.open(QIODevice::ReadOnly)
        || f.size()>262144) return {};
    return f.read(262144);
}

bool publishProject(const QString& target, const QByteArray& data)
{
    QTemporaryFile temp(target + ".XXXXXX");
    if (data.isEmpty() || data.size()>262144 || !temp.open()
        || temp.write(data)!=data.size() || !temp.flush()) return false;
    temp.close();
    if (!temp.rename(target)) return false; // never replace an existing project
    temp.setAutoRemove(false);
    return true;
}
}

bool Timeline::renameSource(const QString& path, const QString& target, bool& retained)
{
    retained = false;
    const auto oldProject = path+projectSuffix, newProject = target+projectSuffix;
    if (QFileInfo::exists(target) || QFileInfo(target).isSymLink()
        || QFileInfo::exists(newProject) || QFileInfo(newProject).isSymLink()) return false;
    if (!QFileInfo::exists(oldProject) && !QFileInfo(oldProject).isSymLink())
        return QFile::rename(path,target);
    const auto original = projectBytes(oldProject);
    auto doc = QJsonDocument::fromJson(original).toVariant().toMap();
    auto source = doc["source"].toMap();
    Timeline check;
    check.m_file = QFileInfo(path);
    check.m_duration = source["duration"].toInt();
    check.m_count = source["tracks"].toInt();
    if (check.m_duration<1 || check.m_duration>86400000 || check.m_count<0 || check.m_count>8
        || source!=check.identity() || !check.valid(doc["edit"].toMap())) return false;
    source["name"] = QFileInfo(target).fileName();
    doc["source"] = source;
    const auto staged = QJsonDocument::fromVariant(doc).toJson();
    // Publish the new metadata first. Even an interruption between operations
    // leaves a matching project beside the only existing video.
    if (!publishProject(newProject,staged)) return false;
    if (projectBytes(oldProject)!=original || !check.current() || !QFile::rename(path,target)) {
        if (projectBytes(newProject)==staged) QFile::remove(newProject);
        return false;
    }
    retained = projectBytes(oldProject)!=original || !QFile::remove(oldProject);
    return true;
}

bool Timeline::locateProject()
{
    const auto path = QFileDialog::getOpenFileName(nullptr,tr("Locate project"),m_file.absolutePath(),
                                                   "DesktopReplay (*.desktopreplay.json)");
    return !path.isEmpty() && relink(path);
}

bool Timeline::relink(const QString& path)
{
    if (!current() || dirty() || !path.endsWith(projectSuffix,Qt::CaseInsensitive)) return false;
    auto doc = QJsonDocument::fromJson(projectBytes(path)).toVariant().toMap();
    auto source = doc["source"].toMap();
    source["name"] = m_file.fileName();
    const auto next = doc["edit"].toMap();
    if (source!=identity() || !valid(next)) return false;
    doc["source"] = source;
    if (!publishProject(m_file.absoluteFilePath()+projectSuffix,QJsonDocument::fromVariant(doc).toJson())) return false;
    m_saved = next;
    if (!push(next)) emit changed();
    return true;
}

QVariantMap Timeline::draft() const
{
    if (m_index < 0 || !current()) return {};
    const auto bytes = projectBytes(m_file.absoluteFilePath()+".desktopreplay.draft.json");
    const auto doc = QJsonDocument::fromJson(bytes).toVariant().toMap();
    const auto edit = doc.value("edit").toMap();
    if (doc.value("draftVersion").toInt() != 1 || doc.value("source").toMap()!=identity() || !valid(edit)) return {};
    return edit;
}

bool Timeline::hasDraft() const { return !draft().isEmpty(); }

bool Timeline::restoreDraft()
{
    const auto edit = draft();
    if (edit.isEmpty()) return false;
    return edit == state() || push(edit);
}

void Timeline::discardDraft()
{
    m_draftTimer.stop();
    if (hasDraft()) QFile::remove(m_file.absoluteFilePath()+".desktopreplay.draft.json");
}

bool Timeline::checkpoint()
{
    m_draftTimer.stop();
    if (!current() || !valid(state())) return false;
    if (!dirty()) { discardDraft(); return true; }
    const auto dest = m_file.absoluteFilePath()+".desktopreplay.draft.json";
    if (QFileInfo(dest).isSymLink() || (QFileInfo::exists(dest) && !hasDraft())) return false;
    QSaveFile file(dest);
    const auto data = QJsonDocument::fromVariant(QVariantMap{{"draftVersion",1},
        {"source",identity()},{"edit",state()}}).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(data)==data.size() && file.commit();
}

bool Timeline::save()
{
    if (!current()) return false;
    const auto path = m_file.absoluteFilePath() + ".desktopreplay.json";
    if (QFileInfo(path).isSymLink()) return false;
    if (QFileInfo::exists(path)) {
        const auto existing = QJsonDocument::fromJson(projectBytes(path)).toVariant().toMap();
        if (existing["source"].toMap()!=identity() || !valid(existing["edit"].toMap())) return false;
    }
    QSaveFile f(path);
    const auto data = QJsonDocument::fromVariant(QVariantMap{{"source", identity()}, {"edit", state()}}).toJson();
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) return false;
    m_saved = state();
    discardDraft();
    emit changed();
    return true;
}

bool Timeline::load()
{
    if (!current()) return false;
    QFile f(m_file.absoluteFilePath() + ".desktopreplay.json");
    if (QFileInfo(f).isSymLink() || !f.open(QIODevice::ReadOnly) || f.size() > 262144) return false;
    const auto data = QJsonDocument::fromJson(f.read(262144)).toVariant().toMap();
    const auto next = data["edit"].toMap();
    if (data["source"].toMap() != identity() || !valid(next)) return false;
    m_saved = next;
    if (!push(next)) emit changed();
    return true;
}

// Inspect titles, make a single keyframe strip, then stream one audio track at a time.
// Retain only 1024 peak values per lane, independent of recording length.
void Timeline::scan(int track)
{
    if (track >= m_count) return;
    auto* p = m_scan = mediaTool(this, track == -2 ? "ffprobe.exe" : "ffmpeg.exe");
    QStringList args{"-v","error","-protocol_whitelist","file"};
    if (track == -2) {
        args << "-select_streams" << "a" << "-show_entries" << "stream_tags=title,handler_name:format_tags=comment"
             << "-of" << "json" << m_file.absoluteFilePath();
    } else {
        args << "-nostdin" << "-threads" << "2" << "-filter_threads" << "1";
        if (track == -1) args << "-skip_frame" << "nokey";
        args << "-i" << m_file.absoluteFilePath();
        if (track == -1) {
            args << "-map" << "0:v:0" << "-vf"
                 << QString("scale=120:68:out_range=full,format=yuvj420p,fps=8000/%1:round=up,tpad=stop_mode=clone:stop=8,tile=8x1").arg(m_duration)
                 << "-frames:v" << "1" << "-c:v" << "mjpeg" << "-f" << "image2pipe" << "pipe:1";
        } else {
            args << "-map" << ("0:a:" + QString::number(track)) << "-ac" << "1" << "-ar" << "8000"
                 << "-f" << "s16le" << "pipe:1";
        }
    }
    // Share one accumulator between process callbacks without detaching a
    // QVariant-backed list for every incoming chunk.
    auto peaks = std::make_shared<QList<int>>(bins,0);
    auto drain = [this, p, track, offset = qint64(0), peaks, odd = QByteArray()]() mutable {
        if (p != m_scan || track < 0) return;
        const QByteArray raw = odd + p->readAllStandardOutput();
        odd = raw.right(raw.size() % 2);
        for (qsizetype i = 0; i + 1 < raw.size(); i += 2, ++offset) {
            const int j = int(offset * bins / (8LL * m_duration));
            if (j >= 0 && j < bins) (*peaks)[j] = qMax((*peaks)[j], qAbs(int(qFromLittleEndian<qint16>(raw.data()+i))));
        }
    };
    if (track >= 0) connect(p, &QProcess::readyReadStandardOutput, this, drain);
    auto done = [this,p,track,peaks] {
        if (p != m_scan) return;
        m_scan = nullptr;
        p->deleteLater();
        if (track == -2) {
            const auto meta = QJsonDocument::fromJson(p->readAllStandardOutput()).toVariant().toMap();
            const auto streams = meta.value("streams").toList();
            const auto tags = meta.value("format").toMap().value("tags").toMap();
            const auto comment = tags.value("comment", tags.value("COMMENT")).toString();
            if (comment.startsWith("DesktopReplay/1,") && comment.size() < 8192) {
                for (const auto& field : comment.mid(16).split(',')) {
                    bool ok = false;
                    const int ms = field.toInt(&ok);
                    if (ok && ms >= 0 && ms < m_duration && m_markers.size() < 512 &&
                        (m_markers.isEmpty() || m_markers.last().toInt() < ms)) m_markers.append(ms);
                }
            }
            for (int i = 0; i < m_count; ++i) {
                const auto tags = streams.value(i).toMap()["tags"].toMap();
                m_names[i] = tags.value("title", tags.value("handler_name")).toString().left(64);
            }
        } else if (track == -1) {
            const auto jpeg = p->readAllStandardOutput();
            if (!jpeg.isEmpty()) m_strip = "data:image/jpeg;base64," + QString::fromLatin1(jpeg.toBase64());
        } else {
            QVariantList row;
            for (int peak : *peaks) row.append(qSqrt(peak / 32768.0));
            m_waves.append(QVariant(row));
        }
        emit scanned();
        scan(track + 1);
    };
    connect(p, &QProcess::finished, this, done);
    connect(p, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) done();
    });
    QTimer::singleShot(120000, p, &QProcess::kill);
    p->setArguments(args);
    p->start();
}
}
