#pragma once
#include <QObject>
#include <QFileInfo>
#include <QProcess>
#include <QVariantMap>

namespace dr {
class Timeline final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY changed)
    Q_PROPERTY(int duration READ duration NOTIFY changed)
    Q_PROPERTY(int length READ length NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(QString strip READ strip NOTIFY scanned)
    Q_PROPERTY(QVariantList waves READ waves NOTIFY scanned)
    Q_PROPERTY(QStringList names READ names NOTIFY scanned)
public:
    ~Timeline() override;
    bool open(const QString& path, int duration, int count, quint64 reserve);
    Q_INVOKABLE void close();
    Q_INVOKABLE bool split(int ms);
    Q_INVOKABLE bool cut(int target, int a, int b);
    Q_INVOKABLE void audio(int track, int gain, bool muted);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE bool save();
    Q_INVOKABLE bool load();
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
private:
    bool push(const QVariantMap& next);
    bool valid(const QVariantMap& next) const;
    bool current() const;
    QVariantMap identity() const;
    void scan(int track);
    QFileInfo m_file;
    int m_duration = 0, m_count = 0, m_index = -1;
    quint64 m_reserve = 0;
    QList<QVariantMap> m_history;
    QVariantMap m_saved;
    QProcess* m_scan = nullptr;
    QString m_strip;
    QVariantList m_waves;
    QStringList m_names;
};
}
