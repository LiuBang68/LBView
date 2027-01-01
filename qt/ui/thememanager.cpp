#include "thememanager.h"

#include <QColor>

namespace {

using Palette = QList<QPair<const char *, const char *>>;

QVariantMap buildPalette(const Palette &items)
{
    QVariantMap map;
    for (const auto &item : items)
        map.insert(QString::fromLatin1(item.first), QColor(QString::fromLatin1(item.second)));
    return map;
}

const Palette kDark = {
    {"bgApp", "#0A1120"}, {"bgTitle", "#0C1526"}, {"bgPanel", "#0E182B"},
    {"bgCard", "#111D33"}, {"bgCard2", "#0C1A2B"}, {"bgInput", "#0A1425"},
    {"bgLog", "#070E1B"}, {"bgBar", "#0B1526"}, {"bgBar2", "#0A1322"}, {"bgSend", "#0D1729"},
    {"borderSoft", "#1A2940"}, {"borderMain", "#1D2C45"}, {"borderLight", "#26385A"}, {"borderHover", "#2B4468"},
    {"textMain", "#E8F0FB"}, {"textSub", "#93A7C4"}, {"textMuted", "#5E7392"}, {"textFaint", "#566B88"},
    {"textLog", "#D6E2F3"},
    {"accent", "#22D3EE"}, {"accentHover", "#67E8F9"}, {"onAccent", "#04121F"},
    {"accentSoft", "#11243A"}, {"accentBorder", "#1E3A57"}, {"accentText", "#7DD3FC"},
    {"green", "#34D399"}, {"greenHover", "#6EE7B7"}, {"onGreen", "#04211A"},
    {"greenSoftBg", "#0E2B26"}, {"greenSoftBorder", "#1D4B40"}, {"greenSoftText", "#6EE7B7"},
    {"red", "#F87171"}, {"redHover", "#FCA5A5"}, {"onRed", "#220707"},
    {"redSoftBg", "#2A1B1F"}, {"redSoftBorder", "#4A2A30"}, {"redSoftText", "#FCA5A5"},
    {"purpleSoftBg", "#251F3F"}, {"purpleText", "#C4B5FD"}, {"amber", "#FBBF24"},
    {"rxBg", "#0E2A3D"}, {"rxText", "#67E8F9"}, {"txBg", "#0E2E25"}, {"txText", "#6EE7B7"},
    {"errBg", "#3A1A1E"}, {"errText", "#FCA5A5"},
    {"scrollThumb", "#22304A"}, {"ghostBg", "#13203A"}, {"ghostHoverBg", "#1B2C4A"},
    {"ghostText", "#B6C7DE"}, {"ghostBorder", "#22304A"}, {"placeholder", "#4E6382"},
    {"winHoverBg", "#1A2A44"}, {"winCloseHover", "#DC2626"}, {"iconHoverBg", "#18263F"},
    {"ghostIcon", "#93A7C4"}, {"ghostIconHover", "#E8F0FB"}
};

const Palette kWarm = {
    {"bgApp", "#F7F4ED"}, {"bgTitle", "#F0EBE1"}, {"bgPanel", "#F2EDE3"},
    {"bgCard", "#FFFFFF"}, {"bgCard2", "#FBF9F4"}, {"bgInput", "#FFFFFF"},
    {"bgLog", "#FBF9F4"}, {"bgBar", "#F0EBE1"}, {"bgBar2", "#F3EFE6"}, {"bgSend", "#F5F1E8"},
    {"borderSoft", "#E8E1D4"}, {"borderMain", "#DDD5C7"}, {"borderLight", "#CFC5B4"}, {"borderHover", "#C9B8A2"},
    {"textMain", "#1F1E1D"}, {"textSub", "#6B655B"}, {"textMuted", "#8A8175"}, {"textFaint", "#9A9082"},
    {"textLog", "#2B2A28"},
    {"accent", "#D97757"}, {"accentHover", "#C96442"}, {"onAccent", "#FFFFFF"},
    {"accentSoft", "#F3E1D7"}, {"accentBorder", "#E4BFAE"}, {"accentText", "#B85C3E"},
    {"green", "#2F8F6B"}, {"greenHover", "#267A5A"}, {"onGreen", "#FFFFFF"},
    {"greenSoftBg", "#E3F0E9"}, {"greenSoftBorder", "#BFDCCD"}, {"greenSoftText", "#236B50"},
    {"red", "#C94F45"}, {"redHover", "#B33F36"}, {"onRed", "#FFFFFF"},
    {"redSoftBg", "#F7E3E0"}, {"redSoftBorder", "#E6BDB8"}, {"redSoftText", "#A63A32"},
    {"purpleSoftBg", "#EDE6F3"}, {"purpleText", "#7A5AA6"}, {"amber", "#C98A3E"},
    {"rxBg", "#E8F0F5"}, {"rxText", "#2F6E8E"}, {"txBg", "#E3F0E9"}, {"txText", "#2F7A5E"},
    {"errBg", "#F7E3E0"}, {"errText", "#A63A32"},
    {"scrollThumb", "#D6CCBC"}, {"ghostBg", "#FFFFFF"}, {"ghostHoverBg", "#EDE6DA"},
    {"ghostText", "#5A544B"}, {"ghostBorder", "#DDD5C7"}, {"placeholder", "#A69C8E"},
    {"winHoverBg", "#E5DED1"}, {"winCloseHover", "#C94F45"}, {"iconHoverBg", "#E8E1D4"},
    {"ghostIcon", "#7A7266"}, {"ghostIconHover", "#1F1E1D"}
};

const Palette kWarmDark = {
    {"bgApp", "#262624"}, {"bgTitle", "#2B2A28"}, {"bgPanel", "#262624"},
    {"bgCard", "#30302E"}, {"bgCard2", "#2B2A28"}, {"bgInput", "#1F1E1D"},
    {"bgLog", "#1F1E1D"}, {"bgBar", "#2B2A28"}, {"bgBar2", "#262624"}, {"bgSend", "#2B2A28"},
    {"borderSoft", "#353431"}, {"borderMain", "#3D3B37"}, {"borderLight", "#4A4742"}, {"borderHover", "#5A554E"},
    {"textMain", "#F0EEE6"}, {"textSub", "#B0ABA0"}, {"textMuted", "#8A857B"}, {"textFaint", "#7A756C"},
    {"textLog", "#E8E5DC"},
    {"accent", "#D97757"}, {"accentHover", "#E08A6C"}, {"onAccent", "#1F1410"},
    {"accentSoft", "#3A2A23"}, {"accentBorder", "#5A3F33"}, {"accentText", "#E8A98F"},
    {"green", "#6FBF9A"}, {"greenHover", "#8FD4B4"}, {"onGreen", "#1F1410"},
    {"greenSoftBg", "#23332C"}, {"greenSoftBorder", "#355247"}, {"greenSoftText", "#8FD4B4"},
    {"red", "#E07A70"}, {"redHover", "#F09A90"}, {"onRed", "#1F1410"},
    {"redSoftBg", "#3A2624"}, {"redSoftBorder", "#5A3A36"}, {"redSoftText", "#F0A8A0"},
    {"purpleSoftBg", "#322B3D"}, {"purpleText", "#C9B4E6"}, {"amber", "#D9A066"},
    {"rxBg", "#1F3038"}, {"rxText", "#7FC8E0"}, {"txBg", "#1F332B"}, {"txText", "#8FD4B4"},
    {"errBg", "#3A2624"}, {"errText", "#F0A8A0"},
    {"scrollThumb", "#4A4742"}, {"ghostBg", "#30302E"}, {"ghostHoverBg", "#3A3936"},
    {"ghostText", "#D8D4CA"}, {"ghostBorder", "#3D3B37"}, {"placeholder", "#7A756C"},
    {"winHoverBg", "#3A3936"}, {"winCloseHover", "#C94F45"}, {"iconHoverBg", "#3A3936"},
    {"ghostIcon", "#A8A399"}, {"ghostIconHover", "#F0EEE6"}
};

const Palette kLight = {
    {"bgApp", "#F5F7FA"}, {"bgTitle", "#FFFFFF"}, {"bgPanel", "#FFFFFF"},
    {"bgCard", "#FFFFFF"}, {"bgCard2", "#F8FAFC"}, {"bgInput", "#FFFFFF"},
    {"bgLog", "#FAFBFD"}, {"bgBar", "#FFFFFF"}, {"bgBar2", "#F8FAFC"}, {"bgSend", "#FFFFFF"},
    {"borderSoft", "#E5EAF1"}, {"borderMain", "#D9E1EC"}, {"borderLight", "#CBD6E5"}, {"borderHover", "#94A3B8"},
    {"textMain", "#0F172A"}, {"textSub", "#64748B"}, {"textMuted", "#94A3B8"}, {"textFaint", "#94A3B8"},
    {"textLog", "#1E293B"},
    {"accent", "#0EA5E9"}, {"accentHover", "#0284C7"}, {"onAccent", "#FFFFFF"},
    {"accentSoft", "#E0F2FE"}, {"accentBorder", "#BAE6FD"}, {"accentText", "#0369A1"},
    {"green", "#10B981"}, {"greenHover", "#059669"}, {"onGreen", "#FFFFFF"},
    {"greenSoftBg", "#ECFDF5"}, {"greenSoftBorder", "#A7F3D0"}, {"greenSoftText", "#047857"},
    {"red", "#EF4444"}, {"redHover", "#DC2626"}, {"onRed", "#FFFFFF"},
    {"redSoftBg", "#FEF2F2"}, {"redSoftBorder", "#FECACA"}, {"redSoftText", "#B91C1C"},
    {"purpleSoftBg", "#F3E8FF"}, {"purpleText", "#7E22CE"}, {"amber", "#D97706"},
    {"rxBg", "#E0F2FE"}, {"rxText", "#0369A1"}, {"txBg", "#DCFCE7"}, {"txText", "#15803D"},
    {"errBg", "#FEE2E2"}, {"errText", "#B91C1C"},
    {"scrollThumb", "#CBD5E1"}, {"ghostBg", "#FFFFFF"}, {"ghostHoverBg", "#F1F5F9"},
    {"ghostText", "#475569"}, {"ghostBorder", "#D9E1EC"}, {"placeholder", "#94A3B8"},
    {"winHoverBg", "#F1F5F9"}, {"winCloseHover", "#EF4444"}, {"iconHoverBg", "#F1F5F9"},
    {"ghostIcon", "#64748B"}, {"ghostIconHover", "#0F172A"}
};

QString normalizeThemeId(const QString &id)
{
    if (id == QLatin1String("warm") || id == QLatin1String("claude")) return QStringLiteral("warm");
    if (id == QLatin1String("warm-dark") || id == QLatin1String("claude-dark")) return QStringLiteral("warm-dark");
    if (id == QLatin1String("light")) return QStringLiteral("light");
    return QStringLiteral("dark");
}

QVariantMap paletteFor(const QString &id)
{
    const QString key = normalizeThemeId(id);
    if (key == QLatin1String("warm")) return buildPalette(kWarm);
    if (key == QLatin1String("warm-dark")) return buildPalette(kWarmDark);
    if (key == QLatin1String("light")) return buildPalette(kLight);
    return buildPalette(kDark);
}

} // namespace

ThemeManager::ThemeManager(QObject *parent)
    : QObject(parent)
    , m_settings(QStringLiteral("LBView"), QStringLiteral("LBView"))
{
    const QString saved = m_settings.value(QStringLiteral("theme"), QStringLiteral("dark")).toString();
    m_current = normalizeThemeId(saved);
    if (m_current != saved) {
        m_settings.setValue(QStringLiteral("theme"), m_current);
        m_settings.sync();
    }
}

void ThemeManager::setCurrentTheme(const QString &id)
{
    const QString normalized = normalizeThemeId(id);
    if (m_current == normalized)
        return;
    m_current = normalized;
    m_settings.setValue(QStringLiteral("theme"), m_current);
    m_settings.sync();
    emit themeChanged();
}

QVariantMap ThemeManager::colors() const
{
    return paletteFor(m_current);
}

QVariantList ThemeManager::themes() const
{
    auto make = [](const QString &id, const QString &name, const QColor &bg, const QColor &accent, const QColor &text) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), id);
        map.insert(QStringLiteral("name"), name);
        map.insert(QStringLiteral("bg"), bg);
        map.insert(QStringLiteral("accent"), accent);
        map.insert(QStringLiteral("text"), text);
        return map;
    };
    return {
        make(QStringLiteral("dark"), QStringLiteral("深色 · 深海"), QColor(QStringLiteral("#0A1120")), QColor(QStringLiteral("#22D3EE")), QColor(QStringLiteral("#E8F0FB"))),
        make(QStringLiteral("warm"), QStringLiteral("暖色 · 陶土"), QColor(QStringLiteral("#F7F4ED")), QColor(QStringLiteral("#D97757")), QColor(QStringLiteral("#1F1E1D"))),
        make(QStringLiteral("warm-dark"), QStringLiteral("暗色 · 暖炭"), QColor(QStringLiteral("#262624")), QColor(QStringLiteral("#D97757")), QColor(QStringLiteral("#F0EEE6"))),
        make(QStringLiteral("light"), QStringLiteral("浅色 · 晴空"), QColor(QStringLiteral("#F5F7FA")), QColor(QStringLiteral("#0EA5E9")), QColor(QStringLiteral("#0F172A")))
    };
}
