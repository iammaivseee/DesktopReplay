#include "app/UpdateChecker.hpp"
#include "diagnostics/Logger.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QStorageInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QVersionNumber>
#include <utility>

namespace dr {
namespace {
constexpr qint64 kMaxInstaller = 512LL * 1024 * 1024;
constexpr qint64 kMaxMetadata = 1024 * 1024;
constexpr int kRetry = 15 * 60 * 1000;
constexpr int kInterval = 6 * 60 * 60 * 1000;

QNetworkRequest request(const QUrl& url, bool installer = false)
{
    QNetworkRequest r(url);
    r.setRawHeader("User-Agent", "DesktopReplay/" DR_APP_VERSION);
    r.setRawHeader("Accept", installer ? "application/octet-stream" : "application/vnd.github+json");
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(30000);
    return r;
}

QString networkError(QNetworkReply* reply)
{
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    // Do not log a signed asset URL returned by a GitHub redirect.
    if (code >= 400) return QStringLiteral("HTTP %1").arg(code);
    if (reply->error() == QNetworkReply::SslHandshakeFailedError) return QStringLiteral("TLS");
    return QStringLiteral("Qt Network %1").arg(int(reply->error()));
}
} // namespace

UpdateChecker::UpdateChecker(QNetworkAccessManager& network, QString installed, QString stagingRoot)
    : m_network(network), m_installed(std::move(installed)),
      m_stagingRoot(stagingRoot.isEmpty() ? QDir::tempPath() : std::move(stagingRoot))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &UpdateChecker::check);
}

UpdateChecker::~UpdateChecker()
{
    blockSignals(true);
    cleanup();
}

void UpdateChecker::start()
{
    if (m_state == "idle") m_timer.start(3000);
}

void UpdateChecker::setState(const QString& state, const QString& error)
{
    m_state = state;
    m_error = error;
    if (!error.isEmpty()) DR_LOG_WARN("Update {}: {}", state.toStdString(), error.toStdString());
    emit changed();
}

void UpdateChecker::check()
{
    if (m_reply || m_state == "verifying" || m_state == "ready" || m_state == "launching") return;
    m_timer.stop();
    auto* reply = m_network.get(request(QUrl(QStringLiteral(
        "https://api.github.com/repos/iammaivseee/DesktopReplay/releases/latest"))));
    m_reply = reply;
    reply->setReadBufferSize(kMaxMetadata + 1);
    connect(reply, &QNetworkReply::readyRead, this, [reply] {
        if (reply->bytesAvailable() > kMaxMetadata) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        m_reply = nullptr;
        reply->deleteLater();
        if (reply->bytesAvailable() > kMaxMetadata) return checkFailed("metadata");
        if (reply->error() != QNetworkReply::NoError) return checkFailed(networkError(reply));
        finishCheck(reply->readAll());
    });
    setState("checking");
}

void UpdateChecker::checkFailed(const QString& reason)
{
    // Keep an already discovered release visible if a later check fails.
    m_timer.start(kRetry);
    setState("checkFailed", reason);
}

void UpdateChecker::finishCheck(const QByteArray& data)
{
    const auto release = QJsonDocument::fromJson(data).object();
    const QString tag = release.value("tag_name").toString();
    static const QRegularExpression pattern(QStringLiteral(R"(^[vV]?(\d+\.\d+\.\d+)$)"));
    const auto match = pattern.match(tag);
    const auto version = QVersionNumber::fromString(match.captured(1));
    if (!match.hasMatch() || version.segmentCount() != 3 || release.value("draft").toBool()
        || release.value("prerelease").toBool()) return checkFailed("metadata");

    m_size = 0;
    m_url.clear();
    m_digest.clear();
    m_version.clear();
    m_timer.start(kInterval);
    DR_LOG_INFO("GitHub update check: installed {}, latest {}", m_installed.toStdString(), tag.toStdString());
    if (version <= QVersionNumber::fromString(m_installed)) return setState("current");

    m_version = match.captured(1);
    const auto name = QStringLiteral("DesktopReplay-Setup-%1.exe").arg(m_version);
    const QUrl expected(QStringLiteral("https://github.com/iammaivseee/DesktopReplay/releases/download/%1/%2")
                            .arg(tag, name));
    static const QRegularExpression sha(QStringLiteral(R"(^sha256:([a-fA-F0-9]{64})$)"));
    for (const auto& value : release.value("assets").toArray()) {
        const auto asset = value.toObject();
        const auto digest = sha.match(asset.value("digest").toString());
        const auto bytes = asset.value("size").toInteger();
        if (asset.value("name").toString() != name || !digest.hasMatch()
            || bytes <= 0 || bytes > kMaxInstaller
            || QUrl(asset.value("browser_download_url").toString()) != expected) continue;
        m_url = expected;
        m_size = bytes;
        m_digest = QByteArray::fromHex(digest.captured(1).toLatin1());
        break;
    }
    // A published release can precede its installer or SHA-256 metadata.
    if (!canDownload()) m_timer.start(kRetry);
    setState("available");
    if (m_announced != m_version) {
        m_announced = m_version;
        emit updateAvailable(m_version);
    }
}

void UpdateChecker::cleanup()
{
    if (auto* reply = std::exchange(m_reply, nullptr)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    m_file.close();
    m_directory.reset();
    m_received = 0;
    emit progressChanged();
}

void UpdateChecker::downloadFailed(const QString& reason)
{
    cleanup();
    m_timer.start(kInterval);
    setState("downloadFailed", reason);
}

void UpdateChecker::cancel()
{
    if (m_state != "downloading") return;
    cleanup();
    m_timer.start(kInterval);
    setState("available");
}

void UpdateChecker::download()
{
    if (!canDownload() || (m_state != "available" && m_state != "downloadFailed"
                            && m_state != "checkFailed")) return;
    m_timer.stop();
    const auto free = QStorageInfo(m_stagingRoot).bytesAvailable();
    if (free >= 0 && free < m_size) return downloadFailed("disk");
    m_directory = std::make_unique<QTemporaryDir>(QDir(m_stagingRoot).filePath("DesktopReplay-XXXXXX"));
    if (!m_directory->isValid()) return downloadFailed("disk");
    m_file.setFileName(m_directory->filePath(QStringLiteral("DesktopReplay-Setup.exe")));
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return downloadFailed("disk");

    auto* reply = m_network.get(request(m_url, true));
    m_reply = reply;
    reply->setReadBufferSize(512 * 1024);
    connect(reply, &QNetworkReply::readyRead, this, &UpdateChecker::readChunk);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply->error() != QNetworkReply::NoError) return downloadFailed(networkError(reply));
        readChunk();
        if (m_reply != reply) return;
        m_reply = nullptr;
        reply->deleteLater();
        if (m_received != m_size) return downloadFailed("integrity");
        if (!m_file.flush()) return downloadFailed("disk");
        m_file.close();
        verify(false);
    });
    setState("downloading");
}

void UpdateChecker::readChunk()
{
    if (!m_reply || !m_reply->bytesAvailable()) return;
    const auto data = m_reply->readAll();
    if (m_received + data.size() > m_size) return downloadFailed("integrity");
    if (m_file.write(data) != data.size()) return downloadFailed("disk");
    // Avoid updating the tray and QML for every network packet.
    const auto percent = 100 * m_received / m_size;
    m_received += data.size();
    if (100 * m_received / m_size != percent) emit progressChanged();
}

void UpdateChecker::setInstallBlocked(bool blocked)
{
    if (m_installBlocked == blocked) return;
    m_installBlocked = blocked;
    emit installBlockedChanged();
}

void UpdateChecker::install()
{
    // Recheck the file in case it changed while the confirmation was pending.
    if (m_state == "ready" && !m_installBlocked) verify(true);
}

void UpdateChecker::verify(bool launch)
{
    if (!m_file.open(QIODevice::ReadOnly)) return downloadFailed("disk");
    if (m_file.size() != m_size) return downloadFailed("integrity");
    m_hash.reset();
    setState("verifying");
    QTimer::singleShot(0, this, [this, launch] { verifyChunk(launch); });
}

void UpdateChecker::verifyChunk(bool launch)
{
    // Yield to the event loop between chunks, including on slow storage.
    const auto bytes = m_file.read(1024 * 1024);
    if (bytes.isEmpty()) return downloadFailed("disk");
    m_hash.addData(bytes);
    if (!m_file.atEnd()) {
        QTimer::singleShot(0, this, [this, launch] { verifyChunk(launch); });
        return;
    }
    m_file.close();
    if (m_hash.result() != m_digest) return downloadFailed("integrity");
    if (!launch) {
        setState("ready");
        emit readyToInstall(m_version);
        return;
    }
    // Verification yields to the UI. A hotkey or an edit may have arrived
    // since confirmation. Keep the download, but require a new confirmation.
    if (m_installBlocked) return setState("ready");
    setState("launching");
    if (!QProcess::startDetached(m_file.fileName(), {})) return downloadFailed("launch");
    m_directory->setAutoRemove(false);
    QCoreApplication::quit();
}
} // namespace dr
