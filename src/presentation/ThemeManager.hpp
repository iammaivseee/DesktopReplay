#pragma once

#include "settings/AppSettings.hpp"

#include <QObject>
#include <QVariantMap>

namespace dr {

// Owns the active color palette. QML consumes semantic tokens only, so adding
// another theme later does not require touching pages or components.
class ThemeManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(bool dark READ isDark NOTIFY modeChanged)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY modeChanged)
    Q_PROPERTY(QString accent READ accent WRITE setAccent NOTIFY accentChanged)

public:
    explicit ThemeManager(QObject* parent = nullptr);

    QString mode() const;
    void setMode(const QString& mode);

    bool isDark() const { return m_mode == ThemeMode::Dark; }
    ThemeMode themeMode() const { return m_mode; }

    QVariantMap colors() const;
    QString accent() const { return m_accent; }
    void setAccent(const QString& accent);

    static QVariantMap paletteFor(ThemeMode mode);

signals:
    void modeChanged();
    void accentChanged();

private:
    void applyMode(ThemeMode mode);

    ThemeMode m_mode = ThemeMode::Dark;
    QString m_accent = QStringLiteral("#0078d4");
};

}  // namespace dr
