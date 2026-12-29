#include "app/Sequence.hpp"
#include "app/MediaTool.hpp"
#include <QDateTime>
#include <QFileDialog>
#include <QJsonDocument>
#include <QDir>
#include <QStorageInfo>
#include <QSaveFile>
#include <algorithm>
#include <cmath>

namespace dr {
namespace {
constexpr int maxItems = 100;
QString seconds(int ms) { return QString::number(ms / 1000., 'f', 3); }
int span(const QVariantMap& row) { return row.value("out").toInt() - row.value("in").toInt(); }
QStringList probeArgs(const QString& path)
{
    return {"-v","error","-protocol_whitelist","file","-show_data_hash","sha256",
        "-show_entries","format=duration:format_tags=comment:stream=codec_type,codec_name,width,height,pix_fmt,time_base,r_frame_rate,sample_rate,channels,extradata_hash:stream_tags=handler_name,title",
        "-of","json",path};
}
QVariantMap inspect(const QByteArray& data)
{
    const auto doc = QJsonDocument::fromJson(data).toVariant().toMap();
    const auto format = doc.value("format").toMap();
    const double duration = format.value("duration").toDouble();
    if (!(duration > 0 && duration <= 86400)) return {};
    QVariantMap result{{"duration",qRound(duration*1000)}};
    QStringList roles;
    QVariantList gains, signature, marks;
    for (const auto& stream : doc.value("streams").toList()) {
        auto fields = stream.toMap();
        const auto type = fields.value("codec_type").toString();
        const auto tags = fields.take("tags").toMap();
        if (type == "video") {
            if (result.contains("width")) return {};
            const int w = fields.value("width").toInt(), h = fields.value("height").toInt();
            if (w < 2 || h < 2 || w > 8192 || h > 8192) return {};
            const auto ratio = fields.value("r_frame_rate").toString().split('/');
            const double rate = ratio.value(0).toDouble() / std::max(1.,ratio.value(1).toDouble());
            result["width"] = w;
            result["height"] = h;
            result["fps"] = qBound(1, qRound(std::min(rate,120.)),120);
            result["codec"] = fields.value("codec_name");
        } else if (type == "audio") {
            auto title = tags.value("title",tags.value("handler_name")).toString();
            if (title == "System audio") title = "Game";
            if (title != "Game" && title != "Microphone" && title != "Voice chat" &&
                !(title.size()==7 && title.startsWith("Track ") && title.back()>='2' && title.back()<='8'))
                title = roles.isEmpty() ? "Game" : "Track " + QString::number(roles.size()+1);
            if (roles.contains(title)) title = "Track " + QString::number(roles.size()+1);
            roles << title;
            gains << 100;
        } else continue;
        signature.append(fields);
    }
    if (!result.contains("width") || roles.size()>8) return {};
    const auto tags = format.value("tags").toMap();
    const auto comment = tags.value("comment",tags.value("COMMENT")).toString();
    if (comment.startsWith("DesktopReplay/1,") && comment.size()<8192) {
        for (const auto& ms : comment.mid(16).split(',')) {
            bool ok = false;
            const int t = ms.toInt(&ok);
            if (ok && t >= 0 && t < result.value("duration").toInt()) marks.append(t);
        }
    }
    result["roles"] = roles;
    result["gains"] = gains;
    result["markers"] = marks;
    result["signature"] = QString::fromUtf8(QJsonDocument::fromVariant(signature).toJson(QJsonDocument::Compact));
    return result;
}
}

Sequence::Sequence()
{
    connect(this,&Sequence::changed,this,&Sequence::progressChanged);
    m_guard.setInterval(500);
    connect(&m_guard,&QTimer::timeout,this,[this] {
        if (m_temp && !space()) {
            cancel();
            emit notice(tr("Disk reserve reached. Export cancelled."), false);
        }
    });
}
Sequence::~Sequence() { cancel(); }

void Sequence::setRoot(const QString& path)
{
    const auto root = path.isEmpty() ? QString() : QDir(path).canonicalPath();
    if (root == m_root || dirty() || m_progress>=0) return;
    m_root = root;
    m_items.clear();
    m_saved.clear();
    m_history.clear();
    m_project.clear();
    emit changed();
}

QString Sequence::source(const QString& name) const
{
    if (name.isEmpty() || m_root.isEmpty() || name.contains(':') || QFileInfo(name).fileName()!=name) return {};
    const QFileInfo f(QDir(m_root).filePath(name));
    if (!f.isFile() || f.isSymLink() || f.isJunction() || f.canonicalPath()!=m_root ||
        (f.suffix().toLower()!="mp4" && f.suffix().toLower()!="mkv")) return {};
    return f.absoluteFilePath();
}

bool Sequence::available(int i) const
{
    const auto row = m_items.value(i).toMap();
    const QFileInfo file(source(row.value("name").toString()));
    return file.isFile() && file.size()==row.value("bytes").toLongLong() &&
        file.lastModified().toMSecsSinceEpoch()==row.value("mtime").toLongLong();
}

QVariantList Sequence::items() const
{
    QVariantList result;
    for (int i=0; i<m_items.size(); ++i) {
        auto row = m_items.at(i).toMap();
        row.remove("signature");
        row["missing"] = !available(i);
        result.append(row);
    }
    return result;
}

int Sequence::duration() const
{
    int sum=0;
    for (const auto& item : m_items) sum += span(item.toMap());
    return sum;
}

QStringList Sequence::roles() const
{
    QStringList all;
    for (const auto& item : m_items)
        for (const auto& role : item.toMap().value("roles").toStringList())
            if (!all.contains(role)) all.append(role);
    return all;
}

bool Sequence::copy() const
{
    if (m_items.isEmpty()) return false;
    const auto first = m_items.first().toMap();
    for (const auto& item : m_items) {
        const auto row = item.toMap();
        if (row["in"].toInt()!=0 || row["out"]!=row["duration"] || row["signature"]!=first["signature"]
            || row["roles"].toStringList()!=first["roles"].toStringList()) return false;
        for (const auto& gain : row["gains"].toList()) if (gain.toInt()!=100) return false;
    }
    return true;
}

QString Sequence::summary() const
{
    if (m_items.isEmpty()) return {};
    const auto head=m_items.first().toMap();
    auto labels=roles();
    for (auto& title : labels) {
        if (title=="Game") title=tr("Game audio");
        else if (title=="Voice chat") title=tr("Voice chat");
        else if (title=="Microphone") title=tr("Microphone");
    }
    return tr("%1 × %2 · %3 FPS · %4 · %5 s · %6").arg(head["width"].toInt()).arg(head["height"].toInt())
        .arg(head["fps"].toInt()).arg(copy() ? head["codec"].toString() : "H.264")
        .arg(seconds(duration()),labels.join(" / "));
}

bool Sequence::commit(QVariantList next)
{
    if (m_progress>=0 || next.size()>maxItems || next==m_items) return false;
    qint64 length = 0;
    for (const auto& item : next) length += span(item.toMap());
    if (length>86400000) return false;
    m_history.append(m_items);
    if (m_history.size()>64) m_history.removeFirst();
    m_items = std::move(next);
    emit changed();
    return true;
}

void Sequence::clearProject()
{
    if (m_progress>=0) return;
    m_items.clear();
    m_saved.clear();
    m_history.clear();
    m_projectBytes.clear();
    m_project.clear();
    emit changed();
}

void Sequence::undo()
{
    if (m_progress<0 && canUndo()) { m_items=m_history.takeLast(); emit changed(); }
}

bool Sequence::move(int i,int to)
{
    if (!validIndex(i) || !validIndex(to)) return false;
    auto next=m_items;
    next.move(i,to);
    return commit(next);
}

bool Sequence::remove(int i)
{
    if (!validIndex(i)) return false;
    auto next=m_items;
    next.removeAt(i);
    return commit(next);
}

bool Sequence::split(int i,int at)
{
    if (!validIndex(i)) return false;
    auto next=m_items;
    auto left=next[i].toMap(), right=left;
    if (at<=left["in"].toInt() || at>=left["out"].toInt()) return false;
    left["out"]=at;
    right["in"]=at;
    next[i]=left;
    next.insert(i+1,right);
    return commit(next);
}

bool Sequence::trim(int i,int first,int last)
{
    if (!validIndex(i)) return false;
    auto next=m_items;
    auto row=next[i].toMap();
    if (first < 0 || last <= first || last > row["duration"].toInt()) return false;
    row["in"]=first;
    row["out"]=last;
    next[i]=row;
    return commit(next);
}

bool Sequence::gain(int i,int track,int percent)
{
    if (!validIndex(i) || percent<0 || percent>200) return false;
    auto next=m_items;
    auto row=next[i].toMap();
    auto gains=row["gains"].toList();
    if (track<0 || track>=gains.size()) return false;
    gains[track]=percent;
    row["gains"]=gains;
    next[i]=row;
    return commit(next);
}

void Sequence::run(const QString& tool, QStringList args, std::function<void(QByteArray)> done)
{
    auto* p = m_job = mediaTool(this,tool);
    auto complete = [this,p,done](bool ok) {
        if (m_job!=p) return;
        m_job=nullptr;
        p->deleteLater();
        if (!ok) return finish(tr("Media processing failed. Check the source files and free space."),false);
        done(p->readAllStandardOutput());
    };
    if (tool=="ffmpeg.exe") {
        args.prepend("pipe:1");
        args.prepend("-progress");
        connect(p,&QProcess::readyReadStandardOutput,this,[this,p] {
            while (p==m_job && p->canReadLine()) {
                const auto line=p->readLine();
                if (!line.startsWith("out_time_us=")) continue;
                const double ms=line.mid(12).trimmed().toDouble()/1000.;
                const int pct=m_part>=m_items.size() || copy()
                    ? int((copy()?5:90) + (copy()?92:7)*ms/duration())
                    : int(85*(m_part+ms/span(m_items[m_part].toMap()))/m_items.size());
                if (pct>m_progress && pct<=97) { m_progress=pct; emit progressChanged(); }
            }
        });
    }
    connect(p,&QProcess::finished,this,[complete](int code,QProcess::ExitStatus status) {
        complete(!code && status==QProcess::NormalExit);
    });
    connect(p,&QProcess::errorOccurred,this,[complete](QProcess::ProcessError e) {
        if (e==QProcess::FailedToStart) complete(false);
    });
    if (tool=="ffprobe.exe") QTimer::singleShot(15000,p,&QProcess::kill);
    p->setArguments(args);
    p->start();
}

void Sequence::finish(const QString& msg,bool ok)
{
    m_guard.stop();
    m_temp.reset();
    m_progress=-1;
    emit changed();
    emit notice(msg,ok);
}

// A direct signal handler may cancel and even start a different job.
bool Sequence::announceProgress()
{
    const auto generation=m_cancelGeneration;
    emit changed();
    return generation==m_cancelGeneration;
}

void Sequence::cancel()
{
    if (m_progress<0) return;
    ++m_cancelGeneration;
    if (auto* p=std::exchange(m_job,nullptr)) {
        p->kill();
        p->waitForFinished(3000);
        p->deleteLater();
    }
    m_guard.stop();
    m_temp.reset();
    m_progress=-1;
    emit changed();
}

bool Sequence::append(const QString& name,int first,int last)
{
    const auto path=source(name);
    if (m_progress>=0 || path.isEmpty() || m_items.size()>=maxItems) return false;
    const QFileInfo original(path);
    const auto size = original.size(), stamp = original.lastModified().toMSecsSinceEpoch();
    m_progress=0;
    if (!announceProgress()) return false;
    run("ffprobe.exe",probeArgs(path),[=,this](const QByteArray& data) {
        auto row=inspect(data);
        const int length=row.value("duration").toInt();
        const int end=last ? std::min(last,length) : length;
        const QFileInfo current(source(name));
        if (row.isEmpty() || first<0 || first>=end || size!=current.size()
            || stamp!=current.lastModified().toMSecsSinceEpoch())
            return finish(tr("Invalid clip or range."),false);
        row["name"]=name;
        row["bytes"]=size;
        row["mtime"]=stamp;
        row["in"]=first;
        row["out"]=end;
        auto next=m_items;
        next.append(row);
        m_progress=-1;
        if (!commit(next)) finish(tr("Invalid clip or range."),false);
    });
    return true;
}

bool Sequence::relink(int i,const QString& name)
{
    if (!validIndex(i)) return false;
    const QFileInfo f(source(name));
    auto next=m_items;
    auto row=next[i].toMap();
    if (!f.isFile() || f.size()!=row["bytes"].toLongLong() ||
        f.lastModified().toMSecsSinceEpoch()!=row["mtime"].toLongLong()) return false;
    row["name"]=name;
    next[i]=row;
    return commit(next);
}

bool Sequence::save(const QString& path)
{
    if (m_items.isEmpty() || m_progress>=0) return false;
    auto dest = path.isEmpty() ? m_project : path;
    if (dest.isEmpty()) dest=QFileDialog::getSaveFileName(nullptr,tr("Save sequence"),m_root+"/Sequence.drseq","DesktopReplay (*.drseq)");
    if (dest.isEmpty() || !dest.endsWith(".drseq",Qt::CaseInsensitive) || QFileInfo(dest).isSymLink()
        || (QFileInfo::exists(dest) && dest!=m_project)) return false;
    if (QFileInfo::exists(dest)) {
        QFile old(dest);
        if (!old.open(QIODevice::ReadOnly) || old.size()>2097152 || old.readAll()!=m_projectBytes) return false;
    }
    const auto data=QJsonDocument::fromVariant(QVariantMap{{"version",2},{"clips",m_items}}).toJson(QJsonDocument::Compact);
    QSaveFile out(dest);
    if (data.size()>2097152 || !out.open(QIODevice::WriteOnly) || out.write(data)!=data.size() || !out.commit()) return false;
    m_projectBytes=data;
    m_project=dest;
    m_saved=m_items;
    emit changed();
    return true;
}

bool Sequence::load(const QString& path)
{
    if (m_progress>=0 || dirty()) return false;
    const auto filename=path.isEmpty() ? QFileDialog::getOpenFileName(nullptr,tr("Open sequence"),m_root,"DesktopReplay (*.drseq)") : path;
    QFile file(filename);
    if (!filename.endsWith(".drseq",Qt::CaseInsensitive) || QFileInfo(filename).isSymLink() ||
        !file.open(QIODevice::ReadOnly) || file.size()>2097152) return false;
    const auto bytes=file.readAll();
    const auto doc=QJsonDocument::fromJson(bytes).toVariant().toMap();
    auto list=doc.value("clips").toList();
    auto integer=[](const QVariant& v, qint64 low, qint64 high) {
        const auto n=QJsonValue::fromVariant(v).toInteger(-1);
        return n>=low && n<=high;
    };
    if (!integer(doc.value("version"),2,2) || list.isEmpty() || list.size()>maxItems) return false;
    qint64 length=0;
    for (auto& item : list) {
        const auto row=item.toMap();
        const auto name=row["name"].toString();
        const int a=row["in"].toInt(), b=row["out"].toInt(), d=row["duration"].toInt();
        const auto channels=row["roles"].toStringList();
        const auto gains=row["gains"].toList();
        if (name.isEmpty() || name.contains(':') || QFileInfo(name).fileName()!=name ||
            !(name.endsWith(".mp4",Qt::CaseInsensitive) || name.endsWith(".mkv",Qt::CaseInsensitive)) ||
            !integer(row["duration"],1,86400000) || !integer(row["in"],0,d-1) || !integer(row["out"],a+1,d) ||
            !integer(row["bytes"],1,INT64_MAX) || !integer(row["mtime"],0,INT64_MAX) ||
            row["roles"].typeId()!=QMetaType::QVariantList || row["gains"].typeId()!=QMetaType::QVariantList ||
            row["markers"].typeId()!=QMetaType::QVariantList || channels.size()>8 || channels.size()!=gains.size()
            || row["signature"].toString().isEmpty() || !integer(row["width"],2,8192)
            || !integer(row["height"],2,8192) || !integer(row["fps"],1,120)) return false;
        for (const auto& gain : gains) if (!integer(gain,0,200)) return false;
        for (const auto& mark : row["markers"].toList()) if (!integer(mark,0,d-1)) return false;
        length+=b-a;
    }
    if (length>86400000) return false;
    m_items=m_saved=list;
    m_projectBytes=bytes;
    m_project=filename;
    m_history.clear();
    emit changed();
    return true;
}

bool Sequence::space(quint64 extra) const
{
    const auto free=QStorageInfo(m_root).bytesAvailable();
    return free>=0 && quint64(free)>m_reserve && quint64(free)-m_reserve>extra;
}

bool Sequence::render()
{
    if (m_progress>=0 || m_items.isEmpty() || roles().size()>8) return false;
    quint64 need=1048576;
    for (int i=0; i<m_items.size(); ++i) {
        if (!available(i)) return false;
        const auto row=m_items[i].toMap();
        need+=quint64(double(row["bytes"].toLongLong())*span(row)/row["duration"].toInt());
        if (!copy()) need+=quint64(span(row))*192*roles().size(); // stereo PCM, 48 kHz
    }
    if (!space(need*(copy()?1:2))) return false;
    m_temp=std::make_unique<QTemporaryDir>(m_root+"/.dr-sequence-XXXXXX");
    if (!m_temp->isValid()) { m_temp.reset(); return false; }
    m_guard.start();
    m_progress=m_part=0;
    if (!announceProgress()) return false;
    validateNext();
    return true;
}

void Sequence::validateNext()
{
    // Projects are untrusted. Re-probe the media before using even a saved
    // stream signature to select lossless concatenation.
    if (m_part==m_items.size()) { m_part=0; nextPart(); return; }
    const auto row=m_items[m_part].toMap();
    run("ffprobe.exe",probeArgs(source(row["name"].toString())),[this,row](const auto& data) {
        const auto real=inspect(data);
        if (real.isEmpty() || real["roles"].toStringList()!=row["roles"].toStringList()
            || real["signature"]!=row["signature"] || real["duration"]!=row["duration"]
            || real["markers"].toList()!=row["markers"].toList()
            || real["fps"]!=row["fps"] || real["width"]!=row["width"] || real["height"]!=row["height"])
            return finish(tr("Invalid clip or range."),false);
        ++m_part;
        validateNext();
    });
}

void Sequence::nextPart()
{
    const auto combined=roles();
    const auto head=m_items.first().toMap();
    if (!copy() && m_part < m_items.size()) {
        if (!available(m_part)) return finish(tr("Invalid clip or range."),false);
        const auto row=m_items[m_part].toMap();
        const auto own=row["roles"].toStringList();
        const auto len=seconds(span(row));
        const int w=head["width"].toInt() & ~1, h=head["height"].toInt() & ~1;
        QStringList args{"-v","error","-nostdin","-n","-threads","1","-filter_complex_threads","1",
            "-ss",seconds(row["in"].toInt()),"-protocol_whitelist","file","-i",source(row["name"].toString())};
        QStringList filters, maps{"-map","[v]"};
        filters << QString("[0:v:0]setpts=PTS-STARTPTS,scale=%1:%2:force_original_aspect_ratio=decrease:force_divisible_by=2,"
            "pad=%1:%2:(ow-iw)/2:(oh-ih)/2,setsar=1,fps=%3,tpad=stop_mode=clone:stop_duration=1,trim=duration=%4,format=yuv420p[v]")
            .arg(w).arg(h).arg(head["fps"].toInt()).arg(len);
        for (int i=0; i<combined.size(); ++i) {
            const int track=own.indexOf(combined[i]);
            const auto label=QString("[a%1]").arg(i);
            QString audio=track<0 ? "anullsrc=r=48000:cl=stereo" :
                QString("[0:a:%1]aresample=48000:async=1:first_pts=0,aformat=channel_layouts=stereo,volume=%2,apad")
                    .arg(track).arg(row["gains"].toList().value(track).toInt()/100.);
            filters << audio+",atrim=duration="+len+",asetpts=N/SR/TB"+label;
            maps << "-map" << label;
        }
        args << "-filter_complex" << filters.join(';') << maps << "-map_metadata" << "-1"
            << "-c:v" << "libx264" << "-crf" << "18" << "-preset" << "veryfast" << "-threads:v" << "2"
            << "-c:a" << "pcm_s16le" << "-t" << len << "-f" << "matroska" << m_temp->filePath(QString::number(m_part)+".mkv");
        run("ffmpeg.exe",args,[this](const auto&) {
            ++m_part;
            m_progress=int(m_part*85/m_items.size());
            if (announceProgress()) nextPart();
        });
        return;
    }
    const bool direct=copy();
    QFile manifest(m_temp->filePath("sequence.ffconcat"));
    if (!manifest.open(QIODevice::NewOnly|QIODevice::WriteOnly)) return finish(tr("Cannot create sequence."),false);
    QByteArray list("ffconcat version 1.0\n"), marks("DesktopReplay/1");
    int elapsed=0;
    for (int i=0; i<m_items.size(); ++i) {
        const auto row=m_items[i].toMap();
        if (!available(i)) return finish(tr("Invalid clip or range."),false);
        const auto path=direct ? source(row["name"].toString()) : m_temp->filePath(QString::number(i)+".mkv");
        if (path.contains('\n') || path.contains('\r')) return finish(tr("Invalid clip or range."),false);
        list+="file '"+path.toUtf8().replace("'","'\\''")+"'\n";
        if (!direct) list+="duration "+seconds(span(row)).toLatin1()+"\n";
        for (const auto& mark : row["markers"].toList()) {
            const auto t=mark.toInt();
            if (t>=row["in"].toInt() && t<row["out"].toInt() && marks.size()<8000)
                marks+=','+QByteArray::number(elapsed+t-row["in"].toInt());
        }
        elapsed+=span(row);
    }
    if (manifest.write(list)!=list.size() || !manifest.flush()) return finish(tr("Cannot create sequence."),false);
    manifest.close();
    QStringList args{"-v","error","-nostdin","-n","-protocol_whitelist","file","-f","concat",
        "-safe","0","-i",manifest.fileName(),"-map","0:v:0","-map","0:a?","-map_metadata","-1",
        "-c:v","copy","-c:a",direct ? "copy" : "aac"};
    if (!direct) args << "-b:a" << "192k";
    for (int i=0; i<combined.size(); ++i) args << QString("-metadata:s:a:%1").arg(i) << "title="+combined[i];
    if (marks.contains(',')) args << "-metadata" << "comment="+QString::fromLatin1(marks);
    args << "-f" << "matroska" << m_temp->filePath("result.mkv");
    m_progress=direct ? 5 : 90;
    if (!announceProgress()) return;
    run("ffmpeg.exe",args,[this](const auto&) { verify(); });
}

void Sequence::verify()
{
    const auto path=m_temp->filePath("result.mkv");
    m_progress=98;
    if (!announceProgress()) return;
    run("ffprobe.exe",probeArgs(path),[this,path](const auto& data) {
        const auto meta=inspect(data);
        const auto error=tr("Sequence verification failed. Originals are unchanged.");
        const auto first=m_items.first().toMap();
        const int mask=copy() ? -1 : ~1;
        if (!space() || meta.isEmpty() || meta["roles"].toStringList()!=roles()
            || meta["width"].toInt()!=(first["width"].toInt() & mask)
            || meta["height"].toInt()!=(first["height"].toInt() & mask)
            || std::abs(meta["duration"].toInt()-duration())>100+int(m_items.size())*3) return finish(error,false);
        for (int i=0; i<m_items.size(); ++i) if (!available(i)) return finish(error,false);
        const auto name=QDateTime::currentDateTime().toString("'Sequence_'yyyyMMdd_hhmmss_zzz'.mkv'");
        const auto dest=QDir(m_root).filePath(name);
        if (QFileInfo::exists(dest) || !QFile::rename(path,dest)) return finish(error,false);
        finish(name,true);
    });
}
} // namespace dr
