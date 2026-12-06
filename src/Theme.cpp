#include "Theme.h"
#include "PlaylistSession.h"
#ifdef Q_OS_MACOS
#include "MacDesktop.h"
#endif

#include <QApplication>
#include <QFile>
#include <QFontMetrics>
#include <QHash>
#include <QMenu>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QProxyStyle>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QStyleFactory>
#include <QStyleHints>
#include <QToolButton>
#include <QVariantAnimation>

#include <cmath>
#include <utility>

namespace {

struct LiveColors {
    QColor accent, accentHover, accentDeep, accent2, accentTint, onAccent;
    QColor surface, panel, raised, border, text, textSecondary, textDim;
};

// Midnight with Gold in Tiling Minimal, the default appearance, as
// Theme::colors() works it out (tst_theme checks they agree). Literals, so
// the colors are right before anything runs. On macOS the default is
// Midnight with Jade in the macOS style.
#ifdef Q_OS_MACOS
LiveColors g_live{
    {0x3F, 0xC7, 0x9A}, {0x65, 0xD2, 0xAE}, {0x2C, 0x8B, 0x6C}, {0x2A, 0x9D, 0x7A}, {0x21, 0x3D, 0x3D}, {0x0B, 0x0C, 0x10},
    {0x15, 0x16, 0x1E}, {0x1A, 0x1B, 0x26}, {0x23, 0x25, 0x36}, {0x23, 0x25, 0x36},
    {0xDD, 0xE3, 0xFB}, {0xA9, 0xB1, 0xD6}, {0x64, 0x6B, 0x92},
};
#else
LiveColors g_live{
    {0xF5, 0xB8, 0x3D}, {0xF7, 0xC6, 0x64}, {0xAC, 0x81, 0x2B}, {0xE0, 0x8A, 0x1E}, {0x46, 0x3A, 0x2B}, {0x0B, 0x0C, 0x10},
    {0x15, 0x16, 0x1E}, {0x1A, 0x1B, 0x26}, {0x23, 0x25, 0x36}, {0x2C, 0x2F, 0x45},
    {0xDD, 0xE3, 0xFB}, {0xA9, 0xB1, 0xD6}, {0x64, 0x6B, 0x92},
};
#endif

Theme::Appearance g_appearance;
bool g_applied = false;

constexpr int kCrossFadeMs = 260;
const QString kCrossFadeName = QStringLiteral("ThemeCrossFade");

QString settingsFile()
{
    return PlaylistSession::configDir() + QStringLiteral("/settings.ini");
}

QColor rgb(QRgb value)
{
    return QColor::fromRgb(value);
}

qreal luminance(const QColor &color)
{
    auto channel = [](float v) { return v <= 0.03928f ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
}

qreal contrast(const QColor &a, const QColor &b)
{
    const qreal la = luminance(a);
    const qreal lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// `color`, lightened (or darkened on a light background) until it stands out
// from `background` by `minimum` (WCAG contrast ratio).
QColor readableOn(const QColor &color, const QColor &background, qreal minimum)
{
    const QColor target = luminance(background) > 0.4 ? QColor(Qt::black) : QColor(Qt::white);
    QColor result = color;
    for (int step = 1; step <= 12 && contrast(result, background) < minimum; ++step)
        result = Theme::mix(color, target, step * 0.06);
    return result;
}

const Theme::Scheme &schemeFor(const QString &id)
{
    for (const Theme::Scheme &scheme : Theme::schemes()) {
        if (scheme.id == id)
            return scheme;
    }
    return Theme::schemes().constFirst();
}

// An unknown id is taken for the default appearance's (the first of each
// list, except on macOS, which starts with an accent and a style of its own).
const Theme::AccentPalette &accentFor(const QString &id)
{
    const QList<Theme::AccentPalette> &list = Theme::accents();
    for (const QString &wanted : {id, Theme::Appearance().accent}) {
        for (const Theme::AccentPalette &accent : list) {
            if (accent.id == wanted)
                return accent;
        }
    }
    return list.constFirst();
}

const Theme::Style &styleFor(const QString &id)
{
    for (const QString &wanted : {id, Theme::Appearance().style}) {
        for (const Theme::Style &style : Theme::styles()) {
            if (style.id == wanted)
                return style;
        }
    }
    return Theme::styles().constFirst();
}

// Known ids only, so what is saved and reported always exists.
Theme::Appearance normalized(const Theme::Appearance &appearance)
{
    return {schemeFor(appearance.theme).id, accentFor(appearance.accent).id, styleFor(appearance.style).id};
}

QString px(int value)
{
    return QString::number(value) + QStringLiteral("px");
}

QString rgba(const QColor &color)
{
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

QString gradient(const QColor &from, const QColor &to, bool vertical = false)
{
    return QStringLiteral("qlineargradient(x1: 0, y1: 0, x2: %1, y2: %2, stop: 0 %3, stop: 1 %4)")
        .arg(vertical ? 0 : 1)
        .arg(vertical ? 1 : 0)
        .arg(rgba(from), rgba(to));
}

QString withoutComments(QString qss)
{
    qss.remove(QRegularExpression(QStringLiteral("/\\*.*?\\*/"), QRegularExpression::DotMatchesEverythingOption));
    return qss;
}

// The QSS template with its comments taken out, read once.
const QString &strippedTemplate()
{
    static const QString text = withoutComments(Theme::styleSheetTemplate());
    return text;
}

const QString kMacStyle = QStringLiteral("macos");
const QString kSystemAccent = QStringLiteral("system");

// What the "macOS" style lays over the template: the system's shapes.
const QString &strippedMacOverlay()
{
    static const QString text = [] {
        QFile qss(QStringLiteral(":/skin/top-player-macos.qss"));
        return qss.open(QIODevice::ReadOnly | QIODevice::Text) ? withoutComments(QString::fromUtf8(qss.readAll())) : QString();
    }();
    return text;
}

QHash<QString, QString> tokens(const Theme::Appearance &appearance)
{
    using Theme::mix;
    using Theme::withAlpha;
    const Theme::Scheme &scheme = schemeFor(appearance.theme);
    const Theme::Style &style = styleFor(appearance.style);
    const Theme::Colors c = Theme::colors(appearance);
    const QColor white(Qt::white);
    const QColor black(Qt::black);
    const QColor end = style.gradients ? (style.softBorders ? mix(c.accent, c.accent2, 0.55) : c.accent2) : c.accent;
    const QColor endHover = style.gradients ? mix(end, c.light ? black : white, 0.15) : c.accentHover;
    const QColor tintStrong = mix(c.panel, c.accent, c.light ? 0.24 : 0.3);
    const QColor hover = mix(c.raised, c.text, c.light ? 0.08 : 0.06);
    const QColor pressed = mix(c.raised, c.text, c.light ? 0.14 : 0.12);
    const QColor selection = mix(c.panel, c.accent, c.light ? 0.16 : 0.24);
    // The cutter's clip stays apart from the accent: sky blue, or violet next to a blue accent.
    const float hue = c.accent.hslHueF() * 360;
    const QColor clip = hue >= 170 && hue <= 235 ? rgb(0xA78BFA) : rgb(0x38BDF8);

    QHash<QString, QString> t;
    auto color = [&t](const char *name, const QColor &value) {
        t.insert(QString::fromLatin1(name), value.alpha() == 255 ? Theme::hex(value) : rgba(value));
    };
    color("surface", c.surface);
    color("panel", c.panel);
    color("raised", c.raised);
    color("border", c.border);
    color("borderStrong", style.softBorders ? c.border : mix(c.border, c.text, 0.08));
    color("field", c.light ? mix(c.raised, c.surface, 0.3) : mix(c.surface, c.panel, 0.3));
    color("text", c.text);
    color("text2", c.textSecondary);
    color("textDim", c.textDim);
    color("rowText", mix(c.text, c.textSecondary, 0.25));
    color("accent", c.accent);
    color("accentHover", c.accentHover);
    color("accentDeep", c.accentDeep);
    color("accent2", c.accent2);
    color("accentTint", c.accentTint);
    color("accentTintStrong", tintStrong);
    color("onAccent", c.onAccent);
    color("hover", hover);
    color("pressed", pressed);
    color("titleLine", mix(c.surface, c.border, 0.75));
    color("controlBackground", c.panel);
    color("actionBar", mix(c.surface, c.panel, 0.55));
    color("chip", mix(c.raised, c.border, 0.25));
    color("chipBorder", mix(c.border, c.text, 0.05));
    color("chipText", mix(c.text, c.textSecondary, 0.5));
    color("chipHover", hover);
    color("chipDisabled", mix(c.panel, c.raised, 0.4));
    color("chipDisabledText", c.textDim);
    color("altRow", mix(c.surface, c.panel, 0.5));
    color("overlay", withAlpha(c.surface, style.gradients && !style.softBorders ? 0.84 : 0.9));
    color("overlayLine", withAlpha(c.text, 0.09));
    color("miniBg", withAlpha(c.surface, 0.78));
    color("miniLine", withAlpha(c.text, 0.12));
    color("accentGlow", withAlpha(c.accent, 0.28));
    color("progressHover", withAlpha(c.accentHover, 0.24));
    color("progressEnd", end);
    color("seekGlow", style.glow ? withAlpha(c.accent, c.light ? 0.18 : 0.3) : QColor(0, 0, 0, 0));
    color("groove", c.light ? mix(c.border, c.raised, 0.2) : mix(c.border, c.raised, 0.3));
    color("handle", c.light ? c.accent : rgb(0xFFFFFF));
    color("scrollHandle", style.softBorders ? mix(c.raised, c.border, 0.6) : c.border);
    color("clip", clip);
    color("menuSelectedText", style.mono ? c.onAccent : (c.light ? c.accentDeep : c.accentHover));

    auto fill = [&t](const char *name, const QString &value) { t.insert(QString::fromLatin1(name), value); };
    fill("accentFill", style.gradients ? gradient(c.accent, end) : Theme::hex(c.accent));
    fill("accentFillHover", style.gradients ? gradient(c.accentHover, endHover) : Theme::hex(c.accentHover));
    fill("accentFillV", style.gradients ? gradient(end, c.accent, true) : Theme::hex(c.accent));
    fill("selection", style.gradients ? gradient(selection, mix(c.panel, end, c.light ? 0.06 : 0.1)) : Theme::hex(selection));
    // Tiling Minimal marks the menu item as a solid block, like a tiling bar.
    fill("menuSelection", style.mono ? Theme::hex(c.accent)
                                     : style.gradients ? gradient(selection, mix(c.panel, end, 0.12))
                                                       : Theme::hex(c.accentTint));
    fill("titleBackground", style.gradients ? gradient(mix(c.surface, c.panel, 0.7), c.surface, true) : Theme::hex(c.surface));
    fill("cardFill", style.gradients ? gradient(c.panel, mix(c.panel, c.raised, 0.5), true) : Theme::hex(c.panel));
    // The play button: a solid accent where white reads on it, else a wash.
    const bool solidPlay = !scheme.light && c.onAccent == white;
    fill("playFill", solidPlay ? (style.gradients ? gradient(c.accent, end) : Theme::hex(c.accent)) : Theme::hex(c.accentTint));
    fill("playFillHover", solidPlay ? (style.gradients ? gradient(c.accentHover, endHover) : Theme::hex(c.accentHover))
                                    : Theme::hex(tintStrong));
    fill("playBorder", solidPlay ? QStringLiteral("none") : QStringLiteral("1px solid ") + Theme::hex(c.accent));

    fill("radius", px(style.radius));
    fill("radiusSmall", px(style.radiusSmall));
    fill("radiusLarge", px(style.radiusLarge));
    fill("radiusCheck", px(std::min(style.radiusSmall, 4)));
    fill("radiusScroll", px(style.radius == 0 ? 0 : 4));
    fill("radiusPlay", px(style.mono ? style.radiusSmall : 15));
    fill("line", style.softBorders ? QStringLiteral("0px") : QStringLiteral("1px"));

    // Whole declarations, where the styles differ in more than a value.
    fill("toolBorder", style.mono ? QStringLiteral("1px solid transparent") : QStringLiteral("none"));
    if (style.mono)
        fill("checkedRule", QStringLiteral("background: transparent; border: 1px solid %1;").arg(Theme::hex(c.accent)));
    else if (style.softBorders)
        fill("checkedRule", QStringLiteral("background: %1;").arg(Theme::hex(c.accentTint)));
    else
        fill("checkedRule", QStringLiteral("background: %1; border-bottom: 2px solid %2;")
                                .arg(Theme::hex(c.accentTint), Theme::hex(c.accent)));
    fill("focusRule", style.mono ? QStringLiteral("border: 2px solid %1; padding: 2px 4px;").arg(Theme::hex(c.accent))
                                 : QStringLiteral("border-color: %1;").arg(Theme::hex(c.accent)));
    fill("headingFont", style.mono ? Theme::monoFontRule() : QString());
    fill("monoFont", Theme::monoFontRule());
#ifdef Q_OS_MACOS
    // The system font, with its digits set to one width (see ControlBar).
    fill("timeFont", QString());
#else
    fill("timeFont", Theme::monoFontRule());
#endif
    // For the macOS style: lines as thin and faint as the system's, and the
    // fill of a panel that floats over the window.
    color("hairline", withAlpha(c.text, c.light ? 0.12 : 0.09));
    color("float", mix(c.panel, c.raised, 0.55));
    color("rowHover", withAlpha(c.text, c.light ? 0.06 : 0.07));
    return t;
}

QPalette paletteFor(const Theme::Colors &c)
{
    QPalette palette;
    palette.setColor(QPalette::Window, c.surface);
    palette.setColor(QPalette::WindowText, c.text);
    palette.setColor(QPalette::Base, c.surface);
    palette.setColor(QPalette::AlternateBase, c.panel);
    palette.setColor(QPalette::Text, c.text);
    palette.setColor(QPalette::Button, c.raised);
    palette.setColor(QPalette::ButtonText, c.text);
    palette.setColor(QPalette::Light, Theme::mix(c.raised, c.text, 0.12));
    palette.setColor(QPalette::Midlight, Theme::mix(c.raised, c.text, 0.06));
    palette.setColor(QPalette::Mid, c.border);
    palette.setColor(QPalette::Dark, Theme::mix(c.surface, QColor(Qt::black), 0.3));
    palette.setColor(QPalette::Highlight, c.accent);
    palette.setColor(QPalette::HighlightedText, c.onAccent);
    palette.setColor(QPalette::ToolTipBase, c.panel);
    palette.setColor(QPalette::ToolTipText, c.text);
    palette.setColor(QPalette::PlaceholderText, c.textDim);
    palette.setColor(QPalette::Link, c.accent);
    palette.setColor(QPalette::LinkVisited, c.accentHover);
    for (QPalette::ColorRole role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(QPalette::Disabled, role, c.textDim);
    return palette;
}

// A snapshot of a window in its old look, fading out over the new one.
class CrossFade : public QWidget
{
public:
    CrossFade(QWidget *window, const QPixmap &snapshot)
        : QWidget(window)
        , m_snapshot(snapshot)
    {
        setObjectName(kCrossFadeName);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(window->rect());
        auto *fade = new QVariantAnimation(this);
        fade->setDuration(kCrossFadeMs);
        fade->setStartValue(1.0);
        fade->setEndValue(0.0);
        fade->setEasingCurve(QEasingCurve::InOutQuad);
        connect(fade, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_opacity = value.toReal();
            update();
        });
        connect(fade, &QVariantAnimation::finished, this, &QObject::deleteLater);
        raise();
        show();
        fade->start();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setOpacity(m_opacity);
        p.drawPixmap(0, 0, m_snapshot);
    }

private:
    QPixmap m_snapshot;
    qreal m_opacity = 1.0;
};

struct Snapshot {
    QPointer<QWidget> window;
    QPixmap pixmap;
};

QList<Snapshot> snapshotWindows()
{
    QList<Snapshot> result;
    for (QWidget *window : QApplication::topLevelWidgets()) {
        const Qt::WindowType type = window->windowType();
        if (!window->isVisible() || window->isMinimized() || (type != Qt::Window && type != Qt::Dialog))
            continue;
        result.append({window, window->grab()});
        // A fade still running is part of the snapshot now.
        for (QWidget *old : window->findChildren<QWidget *>(kCrossFadeName, Qt::FindDirectChildrenOnly))
            delete old;
    }
    return result;
}

} // namespace

const QColor &Theme::Accent = g_live.accent;
const QColor &Theme::AccentHover = g_live.accentHover;
const QColor &Theme::AccentDeep = g_live.accentDeep;
const QColor &Theme::Accent2 = g_live.accent2;
const QColor &Theme::AccentTint = g_live.accentTint;
const QColor &Theme::OnAccent = g_live.onAccent;
const QColor &Theme::Surface = g_live.surface;
const QColor &Theme::Panel = g_live.panel;
const QColor &Theme::Raised = g_live.raised;
const QColor &Theme::Border = g_live.border;
const QColor &Theme::TextPrimary = g_live.text;
const QColor &Theme::TextSecondary = g_live.textSecondary;
const QColor &Theme::TextDim = g_live.textDim;

QColor Theme::withAlpha(const QColor &color, qreal alpha)
{
    QColor result = color;
    result.setAlphaF(static_cast<float>(std::clamp(alpha, 0.0, 1.0)));
    return result;
}

QColor Theme::mix(const QColor &a, const QColor &b, qreal amount)
{
    auto channel = [amount](int from, int to) { return qRound(from + (to - from) * amount); };
    return QColor(channel(a.red(), b.red()), channel(a.green(), b.green()), channel(a.blue(), b.blue()),
                  channel(a.alpha(), b.alpha()));
}

const QList<Theme::Scheme> &Theme::schemes()
{
    // surface, panel, raised, border; text, secondary, dim; accent, accent 2
    // (a deeper or neighboring shade from the theme's own palette).
    static const QList<Scheme> list{
        {QStringLiteral("midnight"), QStringLiteral("Midnight"), false,
         rgb(0x15161E), rgb(0x1A1B26), rgb(0x232536), rgb(0x2C2F45),
         rgb(0xDDE3FB), rgb(0xA9B1D6), rgb(0x646B92), rgb(0x7AA2F7), rgb(0x5B82D9)},
        {QStringLiteral("obsidian"), QStringLiteral("Obsidian"), false,
         rgb(0x121316), rgb(0x1A1C22), rgb(0x22252C), rgb(0x2A2D35),
         rgb(0xF2F3F5), rgb(0xA0A5B5), rgb(0x6B7080), rgb(0x58B4E8), rgb(0x3B8FCC)},
        {QStringLiteral("matte-black"), QStringLiteral("Matte Black"), false,
         rgb(0x0B0B0B), rgb(0x121212), rgb(0x1B1B1B), rgb(0x262626),
         rgb(0xEAEAEA), rgb(0xA3A3A3), rgb(0x606060), rgb(0xE8A33D), rgb(0xC77F2A)},
        {QStringLiteral("catppuccin-mocha"), QStringLiteral("Catppuccin Mocha"), false,
         rgb(0x181825), rgb(0x1E1E2E), rgb(0x292A3E), rgb(0x313244),
         rgb(0xCDD6F4), rgb(0xA6ADC8), rgb(0x6C7086), rgb(0xCBA6F7), rgb(0xB4BEFE)},
        {QStringLiteral("nord"), QStringLiteral("Nord"), false,
         rgb(0x242933), rgb(0x2E3440), rgb(0x3B4252), rgb(0x434C5E),
         rgb(0xECEFF4), rgb(0xB8C0D0), rgb(0x6F7A8F), rgb(0x88C0D0), rgb(0x81A1C1)},
        {QStringLiteral("gruvbox"), QStringLiteral("Gruvbox"), false,
         rgb(0x1D2021), rgb(0x282828), rgb(0x32302F), rgb(0x3C3836),
         rgb(0xEBDBB2), rgb(0xBDAE93), rgb(0x7C6F64), rgb(0xFABD2F), rgb(0xD79921)},
        {QStringLiteral("rose-pine"), QStringLiteral("Rosé Pine"), false,
         rgb(0x191724), rgb(0x1F1D2E), rgb(0x26233A), rgb(0x312E48),
         rgb(0xE0DEF4), rgb(0x908CAA), rgb(0x6E6A86), rgb(0xEBBCBA), rgb(0xEA9A97)},
        {QStringLiteral("everforest"), QStringLiteral("Everforest"), false,
         rgb(0x232A2E), rgb(0x2D353B), rgb(0x343F44), rgb(0x3D484D),
         rgb(0xD3C6AA), rgb(0x9DA9A0), rgb(0x7A8478), rgb(0xA7C080), rgb(0x83C092)},
        {QStringLiteral("kanagawa"), QStringLiteral("Kanagawa"), false,
         rgb(0x16161D), rgb(0x1F1F28), rgb(0x2A2A37), rgb(0x363646),
         rgb(0xDCD7BA), rgb(0xA6A69C), rgb(0x727169), rgb(0x7E9CD8), rgb(0x7FB4CA)},
        {QStringLiteral("catppuccin-latte"), QStringLiteral("Catppuccin Latte"), true,
         rgb(0xE6E9EF), rgb(0xEFF1F5), rgb(0xFBFCFD), rgb(0xCCD0DA),
         rgb(0x4C4F69), rgb(0x6C6F85), rgb(0x8C8FA1), rgb(0x8839EF), rgb(0x7287FD)},
    };
    return list;
}

const QList<Theme::AccentPalette> &Theme::accents()
{
    // Muted, even tones; each blends into a deeper shade of itself.
    static const QList<AccentPalette> list{
        {QStringLiteral("gold"), QStringLiteral("Gold"), BrandGold, BrandAmber},
        {QStringLiteral("native"), QStringLiteral("Theme Native"), {}, {}},
        {QStringLiteral("violet"), QStringLiteral("Iris"), rgb(0x8B7CF6), rgb(0x6E5CE0)},
        {QStringLiteral("ocean"), QStringLiteral("Azure"), rgb(0x4F9CF0), rgb(0x3479D6)},
        {QStringLiteral("cyan"), QStringLiteral("Teal"), rgb(0x2BB5C9), rgb(0x1E8FA6)},
        {QStringLiteral("mint"), QStringLiteral("Jade"), rgb(0x3FC79A), rgb(0x2A9D7A)},
        {QStringLiteral("lime"), QStringLiteral("Olive"), rgb(0xAFC55B), rgb(0x8DA542)},
        {QStringLiteral("sunset"), QStringLiteral("Coral"), rgb(0xF2845C), rgb(0xD9653F)},
        {QStringLiteral("pink"), QStringLiteral("Rose"), rgb(0xEC7A9C), rgb(0xCF5C80)},
        {QStringLiteral("crimson"), QStringLiteral("Ruby"), rgb(0xE5535B), rgb(0xC23A44)},
    };
#ifdef Q_OS_MACOS
    // The system's accent, as it is now: asked each time, it changes with
    // System Settings.
    static QList<AccentPalette> withSystem = list;
    const QColor system = MacDesktop::accentColor();
    const AccentPalette entry{kSystemAccent, QStringLiteral("System"), system, mix(system, QColor(Qt::black), 0.18)};
    if (withSystem.size() == list.size())
        withSystem.append(entry);
    else
        withSystem.last() = entry;
    return withSystem;
#else
    return list;
#endif
}

const QList<Theme::Style> &Theme::styles()
{
    // radius, small, large; gradients, glow, mono, soft borders.
    static const QList<Style> list{
        {QStringLiteral("tiling"), QStringLiteral("Tiling Minimal"),
         QStringLiteral("Crisp accent borders, tight corners, flat fills, monospace headings."), 2, 0, 3, false, false, true, false},
        {QStringLiteral("glass"), QStringLiteral("Glass"),
         QStringLiteral("Tonal gradients, translucent overlays and a soft accent glow."), 7, 5, 12, true, true, false, false},
        {QStringLiteral("soft"), QStringLiteral("Soft"),
         QStringLiteral("Large radii, pill buttons and quiet, low-contrast edges."), 14, 9, 18, true, false, false, true},
#ifdef Q_OS_MACOS
        {kMacStyle, QStringLiteral("macOS"),
         QStringLiteral("Capsule buttons, rounded panels and hairlines, after the system's own look."), 8, 6, 14, false, false,
         false, true},
#endif
    };
    return list;
}

Theme::Colors Theme::colors(const Appearance &appearance)
{
    const Scheme &scheme = schemeFor(appearance.theme);
    const AccentPalette &palette = accentFor(appearance.accent);
    const Style &style = styleFor(appearance.style);
    const bool native = !palette.accent.isValid();
    const QColor white(Qt::white);
    const QColor black(Qt::black);

    Colors c;
    c.light = scheme.light;
    c.surface = scheme.surface;
    c.panel = scheme.panel;
    c.raised = scheme.raised;
    c.border = style.softBorders ? mix(scheme.border, scheme.panel, 0.5) : scheme.border;
    c.text = scheme.text;
    c.textSecondary = scheme.textSecondary;
    c.textDim = scheme.textDim;
    c.accent = readableOn(native ? scheme.accent : palette.accent, scheme.surface, 3.0);
    c.accent2 = readableOn(native ? scheme.accent2 : palette.accent2, scheme.surface, 2.0);
    c.accentHover = scheme.light ? mix(c.accent, black, 0.14) : mix(c.accent, white, 0.2);
    c.accentDeep = mix(c.accent, black, 0.3);
    c.accentTint = mix(scheme.panel, c.accent, scheme.light ? 0.14 : 0.2);
    // White on the accent while it reads well; else near-black, as on the brand gold.
    c.onAccent = contrast(white, c.accent) >= 3.0 ? white : rgb(0x0B0C10);
    return c;
}

bool Theme::isLight()
{
    return schemeFor(g_appearance.theme).light;
}

bool Theme::solidAccentFill()
{
    return !isLight() && OnAccent == QColor(Qt::white);
}

Theme::Appearance Theme::appearance()
{
    return g_appearance;
}

int Theme::pointSize(int points)
{
#ifdef Q_OS_MACOS
    // A point is a pixel on the Mac's screen (72 to the inch); where Qt draws
    // without one (the tests' "offscreen") it is 4/3 of a pixel, as on Linux.
    const QScreen *screen = qGuiApp ? QGuiApplication::primaryScreen() : nullptr;
    const qreal perInch = screen ? screen->logicalDotsPerInchY() : 72.0;
    return qRound(points * 96.0 / std::max<qreal>(perInch, 1.0));
#else
    return points;
#endif
}

QString Theme::monoFontRule()
{
#ifdef Q_OS_MACOS
    // What the Mac has; asking for a font it lacks costs a search at startup.
    return QStringLiteral("font-family: \"Menlo\", monospace;");
#else
    return QStringLiteral("font-family: \"JetBrains Mono\", \"DejaVu Sans Mono\", \"Noto Sans Mono\", monospace;");
#endif
}

void Theme::setAppearance(const Appearance &requested, bool animate)
{
    const Appearance next = normalized(requested);
#ifdef Q_OS_MACOS
    // The system's accent is followed as it changes: applied anew even when
    // the choice of appearance is the same.
    static bool following = false;
    if (!std::exchange(following, true)) {
        MacDesktop::onAccentChanged([] {
            if (g_applied && g_appearance.accent == kSystemAccent) {
                g_applied = false;
                setAppearance(g_appearance);
                g_applied = true;
            }
        });
    }
#endif
    if (g_applied && next == g_appearance)
        return;
    auto *app = qobject_cast<QApplication *>(QCoreApplication::instance());
    const QList<Snapshot> snapshots = animate && app && g_applied ? snapshotWindows() : QList<Snapshot>();

    g_appearance = next;
    const Colors c = colors(next);
    g_live = {c.accent, c.accentHover, c.accentDeep, c.accent2, c.accentTint, c.onAccent,
              c.surface, c.panel, c.raised, c.border, c.text, c.textSecondary, c.textDim};
    if (app) {
        g_applied = true;
#ifdef Q_OS_MACOS
        // What the system draws for the app (the title bars of dialogs, the
        // file dialogs, the share sheet) is dark or light as the theme is,
        // whatever System Settings says.
        QGuiApplication::styleHints()->setColorScheme(c.light ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark);
#endif
        QApplication::setPalette(paletteFor(c));
        app->setStyleSheet(styleSheet(next));
    }
    Q_EMIT notifier()->changed();

    for (const Snapshot &snapshot : snapshots) {
        if (snapshot.window)
            new CrossFade(snapshot.window, snapshot.pixmap);
    }
}

Theme::Appearance Theme::savedAppearance()
{
    const QSettings settings(settingsFile(), QSettings::IniFormat);
    const Appearance defaults;
    return normalized({settings.value(QStringLiteral("appearance/theme"), defaults.theme).toString(),
                       settings.value(QStringLiteral("appearance/accent"), defaults.accent).toString(),
                       settings.value(QStringLiteral("appearance/style"), defaults.style).toString()});
}

void Theme::saveAppearance(const Appearance &appearance)
{
    const Appearance known = normalized(appearance);
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("appearance/theme"), known.theme);
    settings.setValue(QStringLiteral("appearance/accent"), known.accent);
    settings.setValue(QStringLiteral("appearance/style"), known.style);
}

#ifdef Q_OS_MACOS
bool Theme::savedSeeThroughSidebar()
{
    return QSettings(settingsFile(), QSettings::IniFormat).value(QStringLiteral("appearance/seeThroughSidebar"), false).toBool();
}

void Theme::saveSeeThroughSidebar(bool on)
{
    QSettings(settingsFile(), QSettings::IniFormat).setValue(QStringLiteral("appearance/seeThroughSidebar"), on);
}
#endif

QString Theme::styleSheetTemplate()
{
    QFile qss(QStringLiteral(":/skin/top-player.qss"));
    if (!qss.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(qss.readAll());
}

QString Theme::styleSheet(const Appearance &appearance)
{
    const Appearance known = normalized(appearance);
    QString source = strippedTemplate();
    if (known.style == kMacStyle)
        source += strippedMacOverlay();
#ifdef Q_OS_MACOS
    // The template's sizes are Linux's (see pointSize()).
    {
        static const QRegularExpression size(QStringLiteral("font-size:\\s*(\\d+)pt"));
        QString scaled;
        scaled.reserve(source.size());
        qsizetype from = 0;
        for (QRegularExpressionMatchIterator it = size.globalMatch(source); it.hasNext();) {
            const QRegularExpressionMatch match = it.next();
            scaled += QStringView(source).mid(from, match.capturedStart() - from);
            scaled += QStringLiteral("font-size: %1pt").arg(pointSize(match.captured(1).toInt()));
            from = match.capturedEnd();
        }
        scaled += QStringView(source).mid(from);
        source = scaled;
    }
#endif
    const QHash<QString, QString> values = tokens(known);
    QString result;
    result.reserve(source.size() + source.size() / 4);
    qsizetype from = 0;
    while (true) {
        const qsizetype open = source.indexOf(QLatin1Char('@'), from);
        const qsizetype close = open < 0 ? -1 : source.indexOf(QLatin1Char('@'), open + 1);
        if (close < 0) {
            result += QStringView(source).mid(from);
            break;
        }
        const QString name = source.mid(open + 1, close - open - 1);
        const auto value = values.constFind(name);
        result += QStringView(source).mid(from, open - from);
        if (value != values.constEnd()) {
            result += *value;
            from = close + 1;
        } else {
            qWarning("Theme: unknown skin token @%s@", qPrintable(name));
            result += QLatin1Char('@');
            from = open + 1;
        }
    }
    return result;
}

Theme::Notifier *Theme::notifier()
{
    static Notifier *instance = new Notifier;
    return instance;
}

void Theme::bind(QObject *context, const std::function<void()> &refresh)
{
    refresh();
    QObject::connect(notifier(), &Notifier::changed, context, refresh);
}

namespace {

// Fusion, without the desktop's stock icons on dialog buttons (a green tick on
// OK, a red cross on Cancel): they don't fit the flat skin.
class SkinStyle : public QProxyStyle
{
public:
    using QProxyStyle::QProxyStyle;

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *returnData) const override
    {
        if (hint == SH_DialogButtonBox_ButtonsHaveIcons)
            return 0;
        return QProxyStyle::styleHint(hint, option, widget, returnData);
    }

#ifdef Q_OS_MACOS
    // A menu's corners are rounded in the macOS style: what lies outside
    // them has to be see-through, and the system shapes the shadow to fit.
    void polish(QWidget *widget) override
    {
        if (qobject_cast<QMenu *>(widget))
            widget->setAttribute(Qt::WA_TranslucentBackground);
        QProxyStyle::polish(widget);
    }
#endif
};

} // namespace

void applyDarkSkin(QApplication &app)
{
    QApplication::setStyle(new SkinStyle(QStyleFactory::create(QStringLiteral("Fusion"))));
    Q_UNUSED(app);
    // Applied even when the saved appearance is the default one.
    g_applied = false;
    Theme::setAppearance(Theme::savedAppearance());
}

QToolButton *Theme::barButton(QWidget *parent, const QString &text, const QString &toolTip, const char *objectName)
{
    auto *button = new QToolButton(parent);
    button->setObjectName(QString::fromLatin1(objectName));
    button->setProperty("barButton", true);
    button->setText(text);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setToolTip(toolTip);
    button->setFocusPolicy(Qt::NoFocus);
    // Set here rather than in the skin, so the size hint fits the text.
    QFont font = button->font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 0.85);
    button->setFont(font);
    // The skin's padding is not part of a text button's size hint, and the
    // labels must stay readable however narrow the drawer is.
    QFont drawn = font;
#ifdef Q_OS_MACOS
    // There the skin's own size is the larger one (see pointSize()).
    drawn.setPointSizeF(std::max<qreal>(font.pointSizeF(), pointSize(9)));
#endif
    button->setMinimumWidth(QFontMetrics(drawn).horizontalAdvance(text) + 16);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    return button;
}
