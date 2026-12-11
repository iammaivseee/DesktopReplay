#include "presentation/ThemeManager.hpp"

#include <QColor>
#include <QSettings>

namespace dr {
namespace {

struct Palette {
    const char* windowBackground;
    const char* navigationBackground;
    const char* surfaceBackground;
    const char* elevatedSurface;
    const char* controlBackground;
    const char* controlHoverBackground;
    const char* controlPressedBackground;
    const char* controlDisabledBackground;
    const char* borderColor;
    const char* dividerColor;
    const char* textPrimary;
    const char* textSecondary;
    const char* textDisabled;
    const char* accentColor;
    const char* accentForeground;
    const char* accentHoverColor;
    const char* successColor;
    const char* warningColor;
    const char* errorColor;
    const char* focusOutline;
    const char* overlayBackground;
    const char* overlayTextPrimary;
    const char* overlayTextSecondary;
};

// Starting palettes from the design specification, section 18. Two derived
// values (controlDisabledBackground, accentHoverColor) keep all states usable
// without introducing additional colors.
constexpr Palette kDark{
    "#202020", "#191919", "#2B2B2B", "#303030", "#323232", "#383838", "#292929", "#2A2A2A",
    "#393939", "#383838", "#F5F5F5", "#B5B5B5", "#777777", "#60CDFF", "#00344D", "#7AD8FF",
    "#6CCB5F", "#F5C451", "#FF8A80", "#60CDFF", "#2B2B2B", "#F5F5F5", "#B5B5B5",
};

constexpr Palette kLight{
    "#F3F3F3", "#EEEEEE", "#FBFBFB", "#FFFFFF", "#FFFFFF", "#E8E8E8", "#DEDEDE", "#F0F0F0",
    "#D6D6D6", "#E0E0E0", "#1B1B1B", "#616161", "#969696", "#0067C0", "#FFFFFF", "#1975C5",
    "#107C10", "#8A6100", "#C42B1C", "#0067C0", "#FFFFFF", "#1B1B1B", "#616161",
};

QVariantMap toMap(const Palette& palette)
{
    QVariantMap map;
    map.insert(QStringLiteral("windowBackground"), QColor(QString::fromLatin1(palette.windowBackground)));
    map.insert(QStringLiteral("navigationBackground"),
               QColor(QString::fromLatin1(palette.navigationBackground)));
    map.insert(QStringLiteral("surfaceBackground"), QColor(QString::fromLatin1(palette.surfaceBackground)));
    map.insert(QStringLiteral("elevatedSurface"), QColor(QString::fromLatin1(palette.elevatedSurface)));
    map.insert(QStringLiteral("controlBackground"), QColor(QString::fromLatin1(palette.controlBackground)));
    map.insert(QStringLiteral("controlHoverBackground"),
               QColor(QString::fromLatin1(palette.controlHoverBackground)));
    map.insert(QStringLiteral("controlPressedBackground"),
               QColor(QString::fromLatin1(palette.controlPressedBackground)));
    map.insert(QStringLiteral("controlDisabledBackground"),
               QColor(QString::fromLatin1(palette.controlDisabledBackground)));
    map.insert(QStringLiteral("borderColor"), QColor(QString::fromLatin1(palette.borderColor)));
    map.insert(QStringLiteral("dividerColor"), QColor(QString::fromLatin1(palette.dividerColor)));
    map.insert(QStringLiteral("textPrimary"), QColor(QString::fromLatin1(palette.textPrimary)));
    map.insert(QStringLiteral("textSecondary"), QColor(QString::fromLatin1(palette.textSecondary)));
    map.insert(QStringLiteral("textDisabled"), QColor(QString::fromLatin1(palette.textDisabled)));
    map.insert(QStringLiteral("accentColor"), QColor(QString::fromLatin1(palette.accentColor)));
    map.insert(QStringLiteral("accentForeground"), QColor(QString::fromLatin1(palette.accentForeground)));
    map.insert(QStringLiteral("accentHoverColor"), QColor(QString::fromLatin1(palette.accentHoverColor)));
    map.insert(QStringLiteral("successColor"), QColor(QString::fromLatin1(palette.successColor)));
    map.insert(QStringLiteral("warningColor"), QColor(QString::fromLatin1(palette.warningColor)));
    map.insert(QStringLiteral("errorColor"), QColor(QString::fromLatin1(palette.errorColor)));
    map.insert(QStringLiteral("focusOutline"), QColor(QString::fromLatin1(palette.focusOutline)));
    map.insert(QStringLiteral("overlayBackground"), QColor(QString::fromLatin1(palette.overlayBackground)));
    map.insert(QStringLiteral("overlayTextPrimary"), QColor(QString::fromLatin1(palette.overlayTextPrimary)));
    map.insert(QStringLiteral("overlayTextSecondary"),
               QColor(QString::fromLatin1(palette.overlayTextSecondary)));
    return map;
}

}  // namespace

ThemeManager::ThemeManager(QObject* parent)
    : QObject(parent)
{
    QSettings settings(QStringLiteral("DesktopReplay"), QStringLiteral("DesktopReplay"));
    setAccent(settings.value(QStringLiteral("appearance/accent"), m_accent).toString());
}

QString ThemeManager::mode() const
{
    return toString(m_mode);
}

void ThemeManager::setMode(const QString& mode)
{
    applyMode(themeModeFromString(mode, m_mode));
}

void ThemeManager::applyMode(ThemeMode mode)
{
    if (m_mode == mode) {
        return;
    }
    m_mode = mode;
    emit modeChanged();
}

void ThemeManager::setAccent(const QString& accent)
{
    const QColor parsed(accent);
    if (!parsed.isValid()) return;
    const QString value = parsed.name(QColor::HexRgb);
    if (value == m_accent) return;
    m_accent = value;
    QSettings settings(QStringLiteral("DesktopReplay"), QStringLiteral("DesktopReplay"));
    settings.setValue(QStringLiteral("appearance/accent"), value);
    emit accentChanged();
    emit modeChanged();
}

QVariantMap ThemeManager::colors() const
{
    QVariantMap map = paletteFor(m_mode);
    const QColor color(m_accent);
    const double luminance = 0.2126 * color.redF() + 0.7152 * color.greenF() + 0.0722 * color.blueF();
    map.insert(QStringLiteral("accentColor"), color);
    map.insert(QStringLiteral("accentForeground"), QColor(luminance > 0.58 ? Qt::black : Qt::white));
    map.insert(QStringLiteral("accentHoverColor"), luminance > 0.75 ? color.darker(115) : color.lighter(120));
    map.insert(QStringLiteral("focusOutline"), color);
    return map;
}

QVariantMap ThemeManager::paletteFor(ThemeMode mode)
{
    return toMap(mode == ThemeMode::Light ? kLight : kDark);
}

}  // namespace dr
