#include "app/UpdateChecker.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTimer>
#include <QVersionNumber>

#include <memory>

namespace dr {
namespace {
constexpr qint64 kMaxInstaller = 512LL * 1024 * 1024;

QNetworkRequest request(const QUrl& url)
{
    QNetworkRequest r(url);
    r.setRawHeader("User-Agent", "DesktopReplay");
    r.setRawHeader("Accept", "application/vnd.github+json");
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(30000);
    return r;
}

struct Download {
    QTemporaryDir directory;
    QFile file;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    qint64 bytes = 0;
    bool failed = false;
};

void download(QNetworkAccessManager* manager, const QUrl& url, const QByteArray& expected,
              qint64 expectedSize, const bool* russian)
{
    auto state = std::make_shared<Download>();
    if (!state->directory.isValid()) return;
    state->file.setFileName(state->directory.filePath(QStringLiteral("DesktopReplay-Setup.exe")));
    if (!state->file.open(QIODevice::WriteOnly)) return;
    auto* reply = manager->get(request(url));
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, state, expectedSize]() {
        const QByteArray data = reply->readAll();
        state->bytes += data.size();
        if (state->bytes > expectedSize || state->bytes > kMaxInstaller ||
            state->file.write(data) != data.size()) {
            state->failed = true;
            reply->abort();
            return;
        }
        state->hash.addData(data);
    });
    QObject::connect(reply, &QNetworkReply::finished, reply,
                     [reply, state, expected, expectedSize, russian]() {
        state->file.close();
        const bool ok = !state->failed && reply->error() == QNetworkReply::NoError
            && state->bytes == expectedSize && state->hash.result().toHex() == expected;
        const QString detail = reply->error() != QNetworkReply::NoError
            ? reply->errorString()
            : QStringLiteral("%1 / %2 bytes; SHA-256: %3")
                  .arg(state->bytes).arg(expectedSize)
                  .arg(QString::fromLatin1(state->hash.result().toHex()));
        reply->deleteLater();
        if (!ok) {
            QMessageBox::warning(nullptr, QStringLiteral("DesktopReplay"),
                (*russian ? QStringLiteral("Не удалось скачать или проверить обновление.")
                          : QStringLiteral("The update could not be downloaded or verified."))
                + QStringLiteral("\n\n") + detail);
            return;
        }
        if (QMessageBox::question(nullptr, QStringLiteral("DesktopReplay"),
            *russian ? QStringLiteral("Обновление загружено. Закрыть приложение и запустить установщик?")
                     : QStringLiteral("Update downloaded. Close the app and launch the installer?"))
            != QMessageBox::Yes) return;
        const QString path = state->file.fileName();
        if (!QProcess::startDetached(path, {})) {
            QMessageBox::warning(nullptr, QStringLiteral("DesktopReplay"),
                *russian ? QStringLiteral("Не удалось запустить установщик.")
                         : QStringLiteral("Could not launch the installer."));
            return;
        }
        state->directory.setAutoRemove(false);
        QCoreApplication::quit();
    });
}
}

void checkForUpdates(QObject* parent, const bool* russian)
{
    auto* manager = new QNetworkAccessManager(parent);
    QTimer::singleShot(3000, parent, [manager, russian]() {
        auto* reply = manager->get(request(QUrl(QStringLiteral(
            "https://api.github.com/repos/iammaivseee/DesktopReplay/releases/latest"))));
        QObject::connect(reply, &QNetworkReply::finished, reply, [manager, reply, russian]() {
            if (reply->error() != QNetworkReply::NoError || reply->bytesAvailable() > 1024 * 1024) {
                reply->deleteLater();
                return;
            }
            const auto release = QJsonDocument::fromJson(reply->readAll()).object();
            reply->deleteLater();
            if (release.value(QStringLiteral("draft")).toBool() ||
                release.value(QStringLiteral("prerelease")).toBool()) return;
            QString tag = release.value(QStringLiteral("tag_name")).toString();
            if (tag.startsWith(QLatin1Char('v'))) tag.remove(0, 1);
            static const QRegularExpression versionPattern(QStringLiteral("^\\d+\\.\\d+\\.\\d+$"));
            if (!versionPattern.match(tag).hasMatch()) return;
            const auto version = QVersionNumber::fromString(tag);
            if (version <= QVersionNumber::fromString(QStringLiteral(DR_APP_VERSION))) return;
            const QString name = QStringLiteral("DesktopReplay-Setup-%1.exe").arg(tag);
            for (const auto& value : release.value(QStringLiteral("assets")).toArray()) {
                const auto asset = value.toObject();
                if (asset.value(QStringLiteral("name")).toString() != name) continue;
                const QString digest = asset.value(QStringLiteral("digest")).toString();
                static const QRegularExpression hashPattern(QStringLiteral("^sha256:[0-9a-fA-F]{64}$"));
                const QUrl url(asset.value(QStringLiteral("browser_download_url")).toString());
                const qint64 size = static_cast<qint64>(asset.value(QStringLiteral("size")).toDouble());
                if (!hashPattern.match(digest).hasMatch() || size <= 0 || size > kMaxInstaller ||
                    url.scheme() != QStringLiteral("https") || url.host() != QStringLiteral("github.com"))
                    return;
                const QString message = *russian
                    ? QStringLiteral("Доступна версия %1. Скачать обновление?").arg(tag)
                    : QStringLiteral("Version %1 is available. Download the update?").arg(tag);
                if (QMessageBox::question(nullptr, QStringLiteral("DesktopReplay"), message)
                    == QMessageBox::Yes)
                    download(manager, url, digest.mid(7).toLatin1().toLower(), size, russian);
                return;
            }
        });
    });
}
} // namespace dr
