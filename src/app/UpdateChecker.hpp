#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

namespace dr {

class UpdateChecker final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(qint64 size READ size NOTIFY changed)
    Q_PROPERTY(qint64 received READ received NOTIFY progressChanged)
    Q_PROPERTY(bool installBlocked READ installBlocked WRITE setInstallBlocked NOTIFY installBlockedChanged)
    Q_PROPERTY(bool canDownload READ canDownload NOTIFY changed)
public:
    UpdateChecker(QNetworkAccessManager& network, QString installed, QString stagingRoot = {});
    bool installBlocked() const { return m_installBlocked; }
    void setInstallBlocked(bool blocked);
    ~UpdateChecker() override;
    QString state() const { return m_state; }
    QString version() const { return m_version; }
    QString error() const { return m_error; }
    qint64 size() const { return m_size; }
    qint64 received() const { return m_received; }
    bool canDownload() const { return !m_digest.isEmpty(); }
    void start();
    Q_INVOKABLE void check();
    Q_INVOKABLE void download();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void install();
signals:
    void changed();
    void installBlockedChanged();
    void progressChanged();
    void updateAvailable(QString version);
    void readyToInstall(QString version);
private:
    void setState(const QString& state, const QString& error = {});
    void finishCheck(const QByteArray& data);
    void checkFailed(const QString& reason);
    void downloadFailed(const QString& reason);
    void readChunk();
    void verify(bool launch);
    void verifyChunk(bool launch);
    void cleanup();

    QNetworkAccessManager& m_network;
    const QString m_installed, m_stagingRoot;
    bool m_installBlocked = false;
    QTimer m_timer;
    QNetworkReply* m_reply = nullptr;
    QString m_state = QStringLiteral("idle");
    QString m_version, m_announced, m_error;
    QUrl m_url;
    QByteArray m_digest;
    qint64 m_size = 0, m_received = 0;
    std::unique_ptr<QTemporaryDir> m_directory;
    QFile m_file;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
};

} // namespace dr
