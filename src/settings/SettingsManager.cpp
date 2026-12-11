#include "settings/SettingsManager.hpp"

#include "settings/SettingsMigration.hpp"
#include "settings/SettingsValidator.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>

namespace dr {

SettingsManager::SettingsManager(QString filePath)
    : m_filePath(std::move(filePath))
{
}

QString SettingsManager::defaultFilePath()
{
    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return QDir(configDir).filePath(QStringLiteral("settings.json"));
}

QString SettingsManager::defaultOutputDirectory()
{
    QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (videos.isEmpty()) {
        videos = QDir(QStandardPaths::writableLocation(QStandardPaths::HomeLocation))
                     .filePath(QStringLiteral("Videos"));
    }
    return QDir(videos).filePath(QStringLiteral("DesktopReplay"));
}

void SettingsManager::setSettings(AppSettings settings)
{
    m_settings = std::move(settings);
}

void SettingsManager::addWarning(const QString& message)
{
    if (!m_warnings.contains(message)) {
        m_warnings.append(message);
    }
}

bool SettingsManager::load()
{
    clearWarnings();

    QFile file(m_filePath);
    if (!file.exists()) {
        m_settings = defaultSettings();
        const auto validation = SettingsValidator::validate(m_settings);
        m_settings = validation.settings;
        m_warnings.append(validation.warnings);
        return save();
    }

    if (!file.open(QIODevice::ReadOnly)) {
        addWarning(QStringLiteral("Cannot read %1: %2").arg(m_filePath, file.errorString()));
        m_settings = defaultSettings();
        return false;
    }

    const QByteArray payload = file.readAll();
    file.close();

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        addWarning(QStringLiteral("Settings file is damaged: %1").arg(parseError.errorString()));
        recoverFromDamage();
        m_settings = defaultSettings();
        const auto validation = SettingsValidator::validate(m_settings);
        m_settings = validation.settings;
        m_warnings.append(validation.warnings);
        return save();
    }

    QStringList migrationNotes;
    QJsonObject migrated = SettingsMigration::migrate(document.object(), &migrationNotes);
    m_warnings.append(migrationNotes);

    QStringList parseWarnings;
    AppSettings parsed = settingsFromJson(migrated, &parseWarnings);
    m_warnings.append(parseWarnings);

    const auto validation = SettingsValidator::validate(parsed);
    m_settings = validation.settings;
    m_warnings.append(validation.warnings);

    // Persist a migrated or repaired document so the next start is clean.
    const bool needsRewrite = SettingsMigration::schemaVersionOf(document.object()) != kCurrentSchemaVersion
                              || validation.changed;
    if (needsRewrite) {
        return save();
    }
    return true;
}

bool SettingsManager::save()
{
    const auto validation = SettingsValidator::validate(m_settings);
    m_settings = validation.settings;
    m_warnings.append(validation.warnings);

    if (!writeFile()) {
        return false;
    }
    return true;
}

bool SettingsManager::writeFile()
{
    const QFileInfo info(m_filePath);
    QDir directory = info.absoluteDir();
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        addWarning(QStringLiteral("Cannot create settings directory %1").arg(directory.absolutePath()));
        return false;
    }

    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        addWarning(QStringLiteral("Cannot write settings file %1: %2").arg(m_filePath, file.errorString()));
        return false;
    }

    const QJsonDocument document(settingsToJson(m_settings));
    const QByteArray payload = document.toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        addWarning(QStringLiteral("Incomplete settings write to %1: %2").arg(m_filePath, file.errorString()));
        file.cancelWriting();
        return false;
    }

    if (!file.commit()) {
        addWarning(QStringLiteral("Cannot replace settings file %1: %2").arg(m_filePath, file.errorString()));
        return false;
    }
    return true;
}

void SettingsManager::recoverFromDamage()
{
    const QString backup = QStringLiteral("%1.corrupt-%2")
                               .arg(m_filePath, QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    if (QFile::exists(m_filePath) && !QFile::rename(m_filePath, backup)) {
        addWarning(QStringLiteral("Cannot move damaged settings file aside"));
        return;
    }
    addWarning(QStringLiteral("Damaged settings file moved to %1").arg(backup));
}

}  // namespace dr
