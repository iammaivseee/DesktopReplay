#pragma once

#include "settings/AppSettings.hpp"

#include <QString>
#include <QStringList>

namespace dr {

// Loads and persists AppSettings as JSON in the user's configuration directory.
// The file is written atomically through QSaveFile and damaged files are moved
// aside instead of being overwritten silently.
class SettingsManager {
public:
    explicit SettingsManager(QString filePath);

    bool load();
    bool save();

    const AppSettings& settings() const { return m_settings; }
    void setSettings(AppSettings settings);

    QString filePath() const { return m_filePath; }
    const QStringList& warnings() const { return m_warnings; }
    void clearWarnings() { m_warnings.clear(); }

    static QString defaultFilePath();
    static QString defaultOutputDirectory();

private:
    void addWarning(const QString& message);
    bool writeFile();
    void recoverFromDamage();

    QString m_filePath;
    AppSettings m_settings;
    QStringList m_warnings;
};

}  // namespace dr
