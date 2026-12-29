#pragma once
#include <QObject>
#include <QProcess>
#include <QVariantList>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>
#include <functional>

namespace dr {
// A sequence references immutable local clips. All UI edits are source times
// in milliseconds. Only the renderer can create a video file.
class Sequence final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(int duration READ duration NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY changed)
    Q_PROPERTY(bool copy READ copy NOTIFY changed)
    Q_PROPERTY(QStringList roles READ roles NOTIFY changed)
public:
    Sequence();
    ~Sequence() override;
    void setRoot(const QString& path);
    void setReserve(quint64 reserve) { m_reserve = reserve; }
    QVariantList items() const;
    int duration() const;
    bool canUndo() const { return !m_history.isEmpty(); }
    bool dirty() const { return m_items != m_saved; }
    int progress() const { return m_progress; }
    QString summary() const;
    QStringList roles() const;
    bool copy() const;
    Q_INVOKABLE bool append(const QString& name, int first = 0, int last = 0);
    Q_INVOKABLE bool move(int index, int to);
    Q_INVOKABLE bool split(int index, int at);
    Q_INVOKABLE bool trim(int index, int first, int last);
    Q_INVOKABLE bool gain(int index, int track, int percent);
    Q_INVOKABLE bool remove(int index);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void clearProject();
    Q_INVOKABLE bool save(const QString& path = {});
    Q_INVOKABLE bool load(const QString& path = {});
    Q_INVOKABLE bool relink(int index, const QString& name);
    Q_INVOKABLE bool render();
    Q_INVOKABLE void cancel();
signals:
    void changed();
    void progressChanged();
    void notice(const QString& text, bool ok);
private:
    bool available(int index) const;
    bool commit(QVariantList next);
    bool validIndex(int i) const { return m_progress < 0 && i >= 0 && i < m_items.size(); }
    bool announceProgress();
    quint64 m_cancelGeneration = 0;
    void finish(const QString& text, bool ok);
    void nextPart();
    void verify();
    void validateNext();
    QByteArray m_projectBytes;
    void run(const QString& tool, QStringList args, std::function<void(QByteArray)> done);
    bool space(quint64 extra = 0) const;
    QString source(const QString& name) const;
    QString m_root, m_project;
    QVariantList m_items, m_saved;
    QList<QVariantList> m_history;
    quint64 m_reserve = 0;
    int m_progress = -1, m_part = 0;
    std::unique_ptr<QTemporaryDir> m_temp;
    QProcess* m_job = nullptr;
    QTimer m_guard;
};
}
