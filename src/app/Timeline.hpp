#pragma once
#include <QObject>
#include <QFileInfo>
#include <QProcess>
#include <QVariantMap>
#include <QTemporaryDir>
#include <QUrl>
#include <QTimer>
#include <memory>
#include <functional>

namespace dr {
class Timeline final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY changed)
    Q_PROPERTY(int duration READ duration NOTIFY changed)
    Q_PROPERTY(int length READ length NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(double estimate READ estimate NOTIFY changed)
    Q_PROPERTY(QString strip READ strip NOTIFY scanned)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY scanned)
    Q_PROPERTY(QVariantList waves READ waves NOTIFY scanned)
    Q_PROPERTY(QStringList names READ names NOTIFY scanned)
public:
    using SpaceProbe = std::function<qint64(const QString&)>;
    explicit Timeline(SpaceProbe probe = {});
    ~Timeline() override;
    bool open(const QString& path, int duration, int count, quint64 reserve);
    Q_INVOKABLE void close();
    Q_INVOKABLE bool split(int ms);
    Q_INVOKABLE bool cut(int target, int a, int b);
    Q_INVOKABLE void audio(int track, int gain, bool muted);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    int progress() const { return m_progress; }
    double estimate() const;
    Q_INVOKABLE bool render(bool preview, bool mix, bool mkv, int solo);
    Q_INVOKABLE void cancel();
    void setCapturePressure(bool limited);
    Q_INVOKABLE bool save();
    Q_INVOKABLE bool hasDraft() const;
    Q_INVOKABLE bool restoreDraft();
    Q_INVOKABLE void discardDraft();
    Q_INVOKABLE bool checkpoint();
    Q_INVOKABLE bool fades(int inMs, int outMs);
    Q_INVOKABLE bool keepRange(int first, int last);
    Q_INVOKABLE bool load();
    Q_INVOKABLE bool locateProject();
    bool relink(const QString& path);
    static bool renameSource(const QString& path, const QString& target, bool& retained);
    QVariantList markers() const { return m_markers; }
    QVariantMap state() const { return m_history.value(m_index); }
    int duration() const { return m_duration; }
    int length() const;
    bool canUndo() const { return m_index > 0; }
    bool canRedo() const { return m_index + 1 < m_history.size(); }
    bool dirty() const { return state() != m_saved; }
    QString strip() const { return m_strip; }
    QVariantList waves() const { return m_waves; }
    QStringList names() const { return m_names; }
signals:
    void changed();
    void scanned();
    void progressChanged();
    void rendered(const QUrl& file, bool preview, const QString& error);
private:
    void stopJob();
    QStringList arguments(bool preview, bool mix, bool mkv, int solo) const;
    std::unique_ptr<QTemporaryDir> m_temp;
    QProcess* m_job = nullptr;
    bool m_capturePressure = false;
    int m_progress = -1;
    bool push(const QVariantMap& next);
    bool valid(const QVariantMap& next) const;
    bool current() const;
    QVariantMap identity() const;
    void scan(int track);
    QFileInfo m_file;
    int m_duration = 0, m_count = 0, m_index = -1;
    SpaceProbe m_freeBytes;
    quint64 m_reserve = 0;
    QList<QVariantMap> m_history;
    QVariantMap m_saved;
    QTimer m_draftTimer;
    QVariantMap draft() const;
    QProcess* m_scan = nullptr;
    QString m_strip;
    QVariantList m_waves, m_markers;
    QStringList m_names;
};
}
