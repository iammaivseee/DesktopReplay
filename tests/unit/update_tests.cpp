#include <gtest/gtest.h>
#include "app/UpdateChecker.hpp"
#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <cstring>

namespace {
void ensureEventLoop()
{
    static int argc = 1;
    static char name[] = "dr_tests";
    static char* argv[] = {name, nullptr};
    static QCoreApplication app(argc, argv);
}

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

QByteArray release(QString version, QString digest = {}, QString host = "github.com")
{
    const auto name = QStringLiteral("DesktopReplay-Setup-%1.exe").arg(version);
    const auto url = QStringLiteral("https://%1/iammaivseee/DesktopReplay/releases/download/v%2/%3")
        .arg(host, version, name);
    QJsonObject asset{{"name", name}, {"browser_download_url", url}, {"size", 4}, {"digest", digest}};
    return QJsonDocument(QJsonObject{{"tag_name", "v" + version}, {"assets", QJsonArray{asset}}}).toJson();
}

QString hash()
{
    return "sha256:" + QString::fromLatin1(QCryptographicHash::hash("test", QCryptographicHash::Sha256).toHex());
}

class UpdateTest : public testing::Test {
protected:
    static void SetUpTestSuite() { ensureEventLoop(); }
    Network network;
    dr::UpdateChecker updater{network, "0.4.0"};
    void check(const QByteArray& body) {
        updater.check();
        network.last->send(body);
        network.last->finish();
    }
};

TEST_F(UpdateTest, ComparesVersionsAndAnnouncesOnceEvenBeforeInstallerArrives)
{
    int notices = 0;
    QObject::connect(&updater, &dr::UpdateChecker::updateAvailable, [&] { ++notices; });
    check(release("0.3.0"));
    check(release("0.4.0"));
    EXPECT_EQ(updater.state(), "current");
    EXPECT_EQ(notices, 0);
    check(release("0.10.0"));
    EXPECT_EQ(notices, 1);
    EXPECT_FALSE(updater.canDownload());
    check(release("0.10.0", hash(), "example.org"));
    EXPECT_FALSE(updater.canDownload());
    check(release("0.10.0", hash()));
    EXPECT_TRUE(updater.canDownload());
    EXPECT_EQ(notices, 1);
    check(release("1.0.0", hash()));
    EXPECT_EQ(notices, 2);
}

TEST_F(UpdateTest, RecoversFromErrorsAndRejectsPreviewAndBrokenResponses)
{
    updater.check();
    updater.check();
    EXPECT_EQ(network.requests, 1);
    network.last->abort();
    EXPECT_EQ(updater.state(), "checkFailed");
    check("not JSON");
    EXPECT_EQ(updater.error(), "metadata");
    check(R"({"tag_name":"v9.0.0","prerelease":true})");
    EXPECT_FALSE(updater.canDownload());
    check(R"({"tag_name":"v9.0.0","draft":true})");
    EXPECT_TRUE(updater.version().isEmpty());
    check(release("0.5.0", hash()));
    updater.check();
    network.last->abort();
    EXPECT_EQ(updater.version(), "0.5.0");
    EXPECT_TRUE(updater.canDownload());
}

TEST_F(UpdateTest, ReportsProgressAllowsCancelAndVerifiesWithoutInstalling)
{
    check(release("0.5.0", hash()));
    updater.download();
    updater.check();
    EXPECT_EQ(network.requests, 2);
    network.last->send("te");
    EXPECT_EQ(updater.received(), 2);
    updater.cancel();
    EXPECT_EQ(updater.state(), "available");
    EXPECT_EQ(updater.received(), 0);
    updater.download();
    network.last->send("test");
    network.last->finish();
    EXPECT_EQ(updater.state(), "verifying");
    QCoreApplication::processEvents();
    EXPECT_EQ(updater.state(), "ready");
    updater.check();
    EXPECT_EQ(network.requests, 3);
}

TEST_F(UpdateTest, InterruptedInstallerRetriesFromZeroWithoutRepeatingNotice)
{
    int notices = 0;
    QObject::connect(&updater, &dr::UpdateChecker::updateAvailable, [&]{ ++notices; });
    check(release("1.5.1", hash()));
    updater.download();
    network.last->send("xy");
    EXPECT_EQ(updater.received(), 2);
    network.last->disconnectHost();
    EXPECT_EQ(updater.state(), "downloadFailed");
    EXPECT_EQ(updater.received(), 0);
    EXPECT_TRUE(updater.canDownload());
    updater.download();
    EXPECT_EQ(updater.state(), "downloading");
    network.last->send("test");
    network.last->finish();
    QCoreApplication::processEvents();
    EXPECT_EQ(updater.state(), "ready");
    EXPECT_EQ(updater.received(), 4);
    EXPECT_EQ(notices, 1);
    EXPECT_EQ(network.requests, 3);
}

TEST_F(UpdateTest, RejectsOversizeTruncatedOrTamperedInstaller)
{
    check(release("0.5.0", hash()));
    for (const auto& data : {"large", "a", "oops"}) {
        updater.download();
        network.last->send(data);
        if (!network.last->isFinished()) network.last->finish();
        QCoreApplication::processEvents();
        EXPECT_EQ(updater.state(), "downloadFailed");
        EXPECT_EQ(updater.error(), "integrity");
    }
}

// Explicit opt-in only. Fetches the public release into a temporary directory.
// This test never invokes install() and never changes the user's application.
TEST(UpdateLive, DISABLED_GitHubDownload)
{
    ensureEventLoop();
    QNetworkAccessManager network;
    dr::UpdateChecker updater(network, qEnvironmentVariable("DR_TEST_INSTALLED_VERSION", "0.0.0"));
    QEventLoop loop;
    int announcements = 0, progress = 0;
    QObject::connect(&updater, &dr::UpdateChecker::updateAvailable, [&] {
        ++announcements;
        if (!updater.canDownload()) return loop.quit();
        updater.download();
    });
    QObject::connect(&updater, &dr::UpdateChecker::progressChanged, [&] { ++progress; });
    QObject::connect(&updater, &dr::UpdateChecker::changed, [&] {
        qInfo() << updater.state() << updater.version() << updater.received() << updater.error();
        if (updater.state() == "ready" || !updater.error().isEmpty()) loop.quit();
    });
    QTimer::singleShot(150000, &loop, &QEventLoop::quit);
    updater.check();
    loop.exec();
    EXPECT_EQ(announcements, 1);
    EXPECT_GT(progress, 0);
    EXPECT_EQ(updater.received(), updater.size());
    EXPECT_EQ(updater.state(), "ready");
}
} // namespace
