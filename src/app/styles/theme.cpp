#include "theme.h"

#include <QApplication>
#include <QFile>
#include <QPalette>
#include <QStyleHints>

namespace drishti {
namespace {

struct ThemeColor {
    const char *token;
    const char *dark;
    const char *light;
};

// Avalonia's Windows theme brushes, used by the Qt stylesheet.
constexpr ThemeColor colors[] = {
    {"@appBackground@", "#0B0D12", "#F4F6FB"},
    {"@textPrimary@", "#F2F5FB", "#0F172A"},
    {"@accent@", "#6366F1", "#4F46E5"},
    {"@sidebarBackground@", "#10131D", "#FFFFFF"},
    {"@cardBorder@", "#252C3F", "#E2E8F2"},
    {"@textMuted@", "#74809A", "#64748B"},
    {"@surfaceAlt@", "#1B2132", "#F1F4FA"},
    {"@textSecondary@", "#A7B1C6", "#475569"},
    {"@accentSoft@", "#232752", "#EEF2FF"},
    {"@accentSoftHover@", "#2C3166", "#E0E7FF"},
    {"@accentText@", "#B4BBFF", "#4338CA"},
    {"@dangerText@", "#FCA5A5", "#B91C1C"},
    {"@successText@", "#5EE597", "#15803D"},
    {"@surface@", "#151925", "#FFFFFF"},
    {"@codeBackground@", "#10141F", "#F1F4FA"},
    {"@dangerSoft@", "#3A1619", "#FDECEC"},
    {"@danger@", "#EF4444", "#DC2626"},
    {"@bannerBackground@", "#3B1418", "#FDECEC"},
    {"@bannerBorder@", "#7F1D1D", "#F5B5B5"},
    {"@bannerText@", "#FEE2E2", "#7F1D1D"},
    {"@successSoft@", "#12301F", "#E7F8EE"},
    {"@borderStrong@", "#354159", "#CBD5E1"},
    {"@accentHover@", "#7B7EF6", "#4338CA"},
    {"@surfaceAltHover@", "#232B40", "#E8EDF7"},
    {"@accentPressed@", "#4F52DB", "#3730A3"},
    {"@dangerHover@", "#F45C5C", "#EF4444"},
    {"@dangerPressed@", "#DC2626", "#B91C1C"},
};

} // namespace

void Theme::apply(QApplication &app, const QString &mode)
{
    static const QPalette systemPalette = app.palette();
    bool systemLight = systemPalette.color(QPalette::Window).lightness() > 128;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto scheme = app.styleHints()->colorScheme();
    if (scheme != Qt::ColorScheme::Unknown) {
        systemLight = scheme == Qt::ColorScheme::Light;
    }
#endif
    const bool light = mode == QLatin1String("Light") || (mode == QLatin1String("System") && systemLight);

    QFile file(QStringLiteral(":/styles/theme.qss"));
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    QString sheet = QString::fromUtf8(file.readAll());
    for (const ThemeColor &color : colors) {
        sheet.replace(QLatin1String(color.token), QLatin1String(light ? color.light : color.dark));
    }

    QPalette palette = systemPalette;
    palette.setColor(QPalette::Window, QColor(light ? "#F4F6FB" : "#0B0D12"));
    palette.setColor(QPalette::Base, QColor(light ? "#F1F4FA" : "#1B2132"));
    palette.setColor(QPalette::Text, QColor(light ? "#0F172A" : "#F2F5FB"));
    palette.setColor(QPalette::WindowText, palette.color(QPalette::Text));
    palette.setColor(QPalette::ButtonText, palette.color(QPalette::Text));
    palette.setColor(QPalette::PlaceholderText, QColor(light ? "#64748B" : "#74809A"));
    app.setPalette(palette);
    app.setStyleSheet(sheet);
}

} // namespace drishti
