#pragma once
#include <QObject>
#include "app/Timeline.hpp"
#include "app/Sequence.hpp"
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QVariantList>
#include <thread>
#include <atomic>
#include <QThreadPool>

namespace dr {
class ReplayLibrary final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList clips READ clips NOTIFY changed)
    Q_PROPERTY(QObject* sequence READ sequence CONSTANT)
    Q_PROPERTY(QObject* editor READ editor CONSTANT)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
public:
    explicit ReplayLibrary(QObject* parent = nullptr) : QObject(parent) {}
    ~ReplayLibrary() override;
    void setReserve(int mib) { m_reserve = quint64(mib) << 20; m_sequence.setReserve(m_reserve); }
    void setDirectory(const QString& path);
    QVariantList clips() const { return m_clips; }
    int progress() const { return m_progress; }
    QObject* sequence() { return &m_sequence; }
    bool sequenceBusy() const { return m_sequence.dirty() || m_sequence.progress()>=0; }
    QObject* editor() { return &m_editor; }
    void setCapturePressure(bool value) { m_editor.setCapturePressure(value); }
    Q_INVOKABLE bool openEditor(const QString& name, int ms, int tracks);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool contains(const QString& name) const { return m_files.contains(name); }
    Q_INVOKABLE QVariantList search(const QString& query, bool starred, int limit) const;
    Q_INVOKABLE bool favorite(const QString& name) const;
    Q_INVOKABLE void toggleFavorite(const QString& name);
    Q_INVOKABLE void poster(const QString& name);
    Q_INVOKABLE void cancelPoster();
    Q_INVOKABLE QString pausedFrame(QObject* player) const;
    Q_INVOKABLE void findAnchor(const QString& name, qint64 at);
    Q_INVOKABLE void stepFrame(const QString& name, qint64 at, bool forward);
    Q_INVOKABLE bool renameClip(const QString& name, const QString& base);
    Q_INVOKABLE bool trashClip(const QString& name);
    Q_INVOKABLE bool trim(const QString& name, qint64 fromMs, qint64 toMs);
    Q_INVOKABLE void cancel();
signals:
    void changed();
    void anchorFound(const QString& name, qint64 requested, qint64 start);
    void frameAt(const QString& name, qint64 at);
    void posterReady(const QString& name, const QString& data);
    void progressChanged();
    void notice(const QString& text, bool ok);
private:
    QString resolve(const QString& name) const;
    bool reject(const QString& text);
    void extractPoster(const QString& path, bool skipBlack);
    Timeline m_editor;
    Sequence m_sequence;
    QProcess* m_poster = nullptr;
    QProcess* m_step = nullptr;
    QProcess* m_anchor = nullptr;
    QString m_path;
    QString m_root;
    QHash<QString, QFileInfo> m_files;
    QVariantList m_clips;
    int m_progress = -1;
    quint64 m_reserve = 0;
    std::jthread m_worker;
    QThreadPool m_indexer;
    std::atomic_uint m_generation{0};
    QStringList m_favorites;
    QString favoriteKey(const QString& name) const;
};
}
