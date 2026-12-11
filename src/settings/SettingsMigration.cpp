#include "settings/SettingsMigration.hpp"

#include "settings/AppSettings.hpp"

namespace dr {

int SettingsMigration::schemaVersionOf(const QJsonObject& document)
{
    const QJsonValue version = document.value(QStringLiteral("schemaVersion"));
    if (version.isDouble()) {
        return static_cast<int>(version.toDouble());
    }
    return 0;  // pre-versioned configuration
}

QJsonObject SettingsMigration::migrate(QJsonObject document, QStringList* notes)
{
    int version = schemaVersionOf(document);

    if (version > kCurrentSchemaVersion) {
        if (notes != nullptr) {
            notes->append(QStringLiteral("Configuration schema %1 is newer than supported version %2; "
                                         "unknown settings will be ignored")
                              .arg(version)
                              .arg(kCurrentSchemaVersion));
        }
        version = kCurrentSchemaVersion;
    }

    // Version 0 -> 1: the first released schema. The document is kept as-is;
    // missing values are supplied by settingsFromJson().
    if (version < 1) {
        if (notes != nullptr) {
            notes->append(QStringLiteral("Configuration upgraded from schema 0 to 1"));
        }
        version = 1;
    }

    // Version 1 -> 2: the first public build shipped Alt+F9 / Alt+F10 and a
    // 600 s buffer. Those combinations collide with NVIDIA ShadowPlay on the
    // machines seen so far, so upgrade the untouched legacy defaults to the
    // new Alt+F10 / Alt+F11 pair. Custom values are kept.
    if (version < 2) {
        QJsonObject hotkeys = document.value(QStringLiteral("hotkeys")).toObject();
        bool changed = false;
        if (hotkeys.value(QStringLiteral("instantSave")).toString() == QStringLiteral("Alt+F9")) {
            hotkeys.insert(QStringLiteral("instantSave"), QStringLiteral("Alt+F10"));
            changed = true;
        }
        if (hotkeys.value(QStringLiteral("selectiveSave")).toString() == QStringLiteral("Alt+F10")) {
            hotkeys.insert(QStringLiteral("selectiveSave"), QStringLiteral("Alt+F11"));
            changed = true;
        }
        if (changed) {
            document.insert(QStringLiteral("hotkeys"), hotkeys);
        }

        QJsonObject buffer = document.value(QStringLiteral("replayBuffer")).toObject();
        if (buffer.value(QStringLiteral("maxDurationSeconds")).toInt() == 600) {
            buffer.insert(QStringLiteral("maxDurationSeconds"), 605);
            document.insert(QStringLiteral("replayBuffer"), buffer);
            changed = true;
        }

        if (changed && notes != nullptr) {
            notes->append(QStringLiteral("Legacy hotkeys and replay buffer defaults were upgraded"));
        }
        version = 2;
    }

    document.insert(QStringLiteral("schemaVersion"), version);
    return document;
}

}  // namespace dr
