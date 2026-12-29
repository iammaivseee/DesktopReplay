#include <gtest/gtest.h>
#include "app/UpdateChecker.hpp"
#include <QCoreApplication>
#include <QEventLoop>
#include "../UpdateFixture.hpp"
#include <QDir>
#include <QElapsedTimer>

namespace {
void ensureEventLoop()
{
    static int argc = 1;
    static char name[] = "dr_tests";
    static char* argv[] = {name, nullptr};
    static QCoreApplication app(argc, argv);
}

using namespace updateFixture;

class UpdateTest : public testing::Test {
protected:
    static void SetUpTestSuite() { ensureEventLoop(); }
    Network network;
    QTemporaryDir root;
    dr::UpdateChecker updater{network, "0.4.0", root.path()};
    QStringList downloads() const {
        return QDir(root.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    }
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
    EXPECT_TRUE(downloads().isEmpty());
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
        EXPECT_TRUE(downloads().isEmpty());
    }
}

TEST_F(UpdateTest, RejectsChangedInstallerAtConfirmationAndCleansUp)
{
    check(release("1.5.2", hash()));
    updater.download();
    network.last->send("test");
    network.last->finish();
    QCoreApplication::processEvents();
    ASSERT_EQ(updater.state(),"ready");
    ASSERT_EQ(downloads().size(),1);
    QFile file(root.filePath(downloads().first()+"/DesktopReplay-Setup.exe"));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::ExistingOnly));
    ASSERT_EQ(file.write("oops"),4);
    file.close();
    updater.install();
    QCoreApplication::processEvents();
    EXPECT_EQ(updater.state(),"downloadFailed");
    EXPECT_EQ(updater.error(),"integrity");
    EXPECT_TRUE(downloads().isEmpty());
}

TEST_F(UpdateTest, DefersInstallationWhenWorkStartsDuringReverification)
{
    check(release("1.5.2", hash()));
    updater.download();
    network.last->send("test");
    network.last->finish();
    QCoreApplication::processEvents();
    ASSERT_EQ(updater.state(),"ready");
    updater.setInstallBlocked(true);
    updater.install();
    EXPECT_EQ(updater.state(),"ready");
    updater.setInstallBlocked(false);
    updater.install();
    ASSERT_EQ(updater.state(),"verifying");
    updater.setInstallBlocked(true);
    QCoreApplication::processEvents();
    EXPECT_EQ(updater.state(),"ready");
    updater.setInstallBlocked(false);
    QCoreApplication::processEvents();
    EXPECT_EQ(updater.state(),"ready");
    EXPECT_EQ(downloads().size(),1);
}

TEST_F(UpdateTest, PackagedInstallerFromLocalFixture)
{
    const auto path = qEnvironmentVariable("DR_LOCAL_INSTALLER");
    if (path.isEmpty()) GTEST_SKIP() << "Provide a local build to test package transfer";
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    QCryptographicHash digest(QCryptographicHash::Sha256);
    ASSERT_TRUE(digest.addData(&file));
    const auto sha = "sha256:"+QString::fromLatin1(digest.result().toHex());
    for (const auto& installed : {"1.0.0","1.5.0","1.5.1","1.5.2","1.6.0","1.7.0","1.8.0","1.8.2","1.9.0","1.9.1","1.10.0","1.11.0","1.12.0"}) {
        ASSERT_TRUE(file.seek(0));
        dr::UpdateChecker client(network, installed, root.path());
        client.check();
        network.last->send(release(DR_APP_VERSION, sha, "github.com", file.size()));
        network.last->finish();
        ASSERT_TRUE(client.canDownload());
        client.download();
        while (!file.atEnd()) {
            const auto part = file.read(256*1024);
            ASSERT_FALSE(part.isEmpty());
            network.last->send(part);
            ASSERT_EQ(client.received(),file.pos());
        }
        network.last->finish();
        QElapsedTimer clock;
        clock.start();
        while (client.state()=="verifying" && clock.elapsed()<10000)
            QCoreApplication::processEvents();
        ASSERT_EQ(client.state(),"ready");
        ASSERT_EQ(downloads().size(),1);
        std::printf("Simulated %s -> %s: %lld bytes, verified in %lld ms; no launch\n",
                    installed,DR_APP_VERSION,file.size(),clock.elapsed());
    }
    EXPECT_TRUE(downloads().isEmpty());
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
