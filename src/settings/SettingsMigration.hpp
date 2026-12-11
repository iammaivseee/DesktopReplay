#pragma once

#include <QJsonObject>
#include <QStringList>

namespace dr {

// Upgrades a persisted configuration document to the current schema version.
// Keys that are missing are filled from defaults by the parser, so migrations
// only need to translate renamed or restructured values.
class SettingsMigration {
public:
    static QJsonObject migrate(QJsonObject document, QStringList* notes = nullptr);

    static int schemaVersionOf(const QJsonObject& document);
};

}  // namespace dr
