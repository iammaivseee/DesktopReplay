#pragma once
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <cstring>

// In-memory replies. No test using this transport contacts GitHub.
namespace updateFixture {
class Reply final : public QNetworkReply {
public:
    Reply(const QNetworkRequest& r, QObject* parent) : QNetworkReply(parent)
    {
        setRequest(r);
        setUrl(r.url());
        open(ReadOnly | Unbuffered);
    }
    void send(const QByteArray& bytes) { data += bytes; emit readyRead(); }
    void finish() { setFinished(true); emit finished(); }
    void disconnectHost() {
        setError(RemoteHostClosedError, "connection closed");
        finish();
    }
    void abort() override {
        if (isFinished()) return;
        setError(OperationCanceledError, "aborted");
        finish();
    }
    qint64 bytesAvailable() const override { return data.size() + QNetworkReply::bytesAvailable(); }
    qint64 readData(char* dest, qint64 max) override
    {
        const auto count = qMin(max, qint64(data.size()));
        std::memcpy(dest, data.constData(), count);
        data.remove(0, count);
        return count;
    }
private:
    QByteArray data;
};

class Network final : public QNetworkAccessManager {
public:
    Reply* last = nullptr;
    int requests = 0;
    QNetworkReply* createRequest(Operation, const QNetworkRequest& r, QIODevice*) override
    {
        ++requests;
        return last = new Reply(r, this);
    }
};

inline QByteArray release(QString version, QString digest = {}, QString host = "github.com", qint64 size = 4)
{
    const auto name = QStringLiteral("DesktopReplay-Setup-%1.exe").arg(version);
    const auto url = QStringLiteral("https://%1/iammaivseee/DesktopReplay/releases/download/v%2/%3")
        .arg(host, version, name);
    QJsonObject asset{{"name", name}, {"browser_download_url", url}, {"size", size}, {"digest", digest}};
    return QJsonDocument(QJsonObject{{"tag_name", "v" + version}, {"assets", QJsonArray{asset}}}).toJson();
}

inline QString hash()
{
    return "sha256:" + QString::fromLatin1(QCryptographicHash::hash("test", QCryptographicHash::Sha256).toHex());
}

} // namespace updateFixture
