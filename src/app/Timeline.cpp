#include "app/Timeline.hpp"
#include "app/MediaTool.hpp"
#include <QDateTime>
#include <QJsonDocument>
#include <QSaveFile>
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
    if (!next.contains("cuts") || !next.contains("splits") || !next.contains("gains") || !next.contains("mutes")
        || next.size() != 4 || gains.size() != m_count || mutes.size() != m_count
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

bool Timeline::save()
{
    if (!current()) return false;
    const auto path = m_file.absoluteFilePath() + ".desktopreplay.json";
    if (QFileInfo(path).isSymLink()) return false;
    QSaveFile f(path);
    const auto data = QJsonDocument::fromVariant(QVariantMap{{"source", identity()}, {"edit", state()}}).toJson();
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) return false;
    m_saved = state();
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
        args << "-select_streams" << "a" << "-show_entries" << "stream_tags=title,handler_name"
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
            const auto streams = QJsonDocument::fromJson(p->readAllStandardOutput()).toVariant().toMap()["streams"].toList();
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
