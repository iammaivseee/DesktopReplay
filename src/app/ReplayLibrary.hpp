#pragma once
#include <QObject>
#include <QFileInfo>
#include <QHash>
#include <QVariantList>
#include <thread>

namespace dr {
class ReplayLibrary final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList clips READ clips NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
public:
    explicit ReplayLibrary(QObject* parent = nullptr) : QObject(parent) {}
    ~ReplayLibrary() override;
    void setReserve(int mib) { m_reserve = quint64(mib) << 20; }
    void setDirectory(const QString& path);
    QVariantList clips() const { return m_clips; }
    int progress() const { return m_progress; }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool renameClip(const QString& name, const QString& base);
    Q_INVOKABLE bool trashClip(const QString& name);
    Q_INVOKABLE bool trim(const QString& name, qint64 fromMs, qint64 toMs);
    Q_INVOKABLE void cancel();
signals:
    void changed();
    void progressChanged();
    void notice(const QString& text, bool ok);
private:
    QString resolve(const QString& name) const;
    bool reject(const QString& text);
    QString m_path;
    QString m_root;
    QHash<QString, QFileInfo> m_files;
    QVariantList m_clips;
    int m_progress = -1;
    quint64 m_reserve = 0;
    std::jthread m_worker;
};
}
