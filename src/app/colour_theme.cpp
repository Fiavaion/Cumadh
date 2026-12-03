#include "app/colour_theme.h"

#include "app/colour_contrast.h"

#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QStyleHints>
#include <QTimer>
#include <QWidget>

#include <algorithm>

namespace cumadh::app {
namespace {

bool g_fallbackActive = false;

// Widgets with a style sheet (keyboard-readable labels, widget_keys.h) keep the palette they
// were polished with when the application's palette changes: a label made under a dark system
// theme kept its white text on Light's light window (1.1:1). Setting the sheet again polishes
// them with the palette in effect.
void repolishStyleSheetWidgets() {
    for (QWidget* widget : QApplication::allWidgets()) {
        if (!widget->styleSheet().isEmpty()) {
            widget->setStyleSheet(widget->styleSheet());
        }
    }
}

// Repolishes once the event loop is next idle after any theme or palette change (a theme chosen
// here, or the system's own while System is chosen): Qt updates the widgets' class palettes
// during that change, after QStyleHints::colorSchemeChanged, so a repolish from that signal
// came too early.
class PaletteWatcher final : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        const QEvent::Type type = event->type();
        if ((type == QEvent::ThemeChange || type == QEvent::ApplicationPaletteChange) && !m_pending &&
            (watched == qApp || watched->isWidgetType() || watched->isWindowType())) {
            m_pending = true;
            QTimer::singleShot(0, this, [this] {
                m_pending = false;
                repolishStyleSheetWidgets();
            });
        }
        return QObject::eventFilter(watched, event);
    }

  private:
    bool m_pending = false;
};

void watchColourScheme() {
    static bool watching = false;
    if (watching) {
        return;
    }
    watching = true;
    qApp->installEventFilter(new PaletteWatcher(qApp));
}

struct PaletteColours {
    QColor window, windowText, base, alternateBase, text, button, buttonText, highlight, highlightedText,
        placeholder, disabledText, link, linkVisited, light, midlight, mid, dark, shadow;
};

// Chosen against the WCAG 2.2 ratios the tests check (tests/app/ui_settings_test.cpp).
PaletteColours lightColours() {
    return {QColor(0xf0, 0xf0, 0xf0), QColor(0x00, 0x00, 0x00), QColor(0xff, 0xff, 0xff),
            QColor(0xf5, 0xf5, 0xf5), QColor(0x00, 0x00, 0x00), QColor(0xe6, 0xe6, 0xe6),
            QColor(0x00, 0x00, 0x00), QColor(0x1f, 0x5f, 0xa8), QColor(0xff, 0xff, 0xff),
            QColor(0x5f, 0x5f, 0x5f), QColor(0x69, 0x69, 0x69), QColor(0x0b, 0x57, 0xb0),
            QColor(0x6a, 0x2c, 0x9e), QColor(0xff, 0xff, 0xff), QColor(0xe0, 0xe0, 0xe0),
            QColor(0x76, 0x76, 0x76), QColor(0x5a, 0x5a, 0x5a), QColor(0x00, 0x00, 0x00)};
}

PaletteColours darkColours() {
    return {QColor(0x2b, 0x2b, 0x2b), QColor(0xf0, 0xf0, 0xf0), QColor(0x1e, 0x1e, 0x1e),
            QColor(0x26, 0x26, 0x26), QColor(0xf0, 0xf0, 0xf0), QColor(0x3a, 0x3a, 0x3a),
            QColor(0xf0, 0xf0, 0xf0), QColor(0x5b, 0x9b, 0xe6), QColor(0x00, 0x00, 0x00),
            QColor(0xa8, 0xa8, 0xa8), QColor(0x9a, 0x9a, 0x9a), QColor(0x8a, 0xb4, 0xf8),
            QColor(0xc5, 0x8a, 0xf9), QColor(0x5a, 0x5a, 0x5a), QColor(0x48, 0x48, 0x48),
            QColor(0x8c, 0x8c, 0x8c), QColor(0x14, 0x14, 0x14), QColor(0x00, 0x00, 0x00)};
}

} // namespace

QString colourThemeId(ColourTheme theme) {
    switch (theme) {
    case ColourTheme::System: return QStringLiteral("system");
    case ColourTheme::Light: return QStringLiteral("light");
    case ColourTheme::Dark: return QStringLiteral("dark");
    }
    return QStringLiteral("system");
}

ColourTheme colourThemeFromId(const QString& id) {
    if (id == QStringLiteral("light")) {
        return ColourTheme::Light;
    }
    if (id == QStringLiteral("dark")) {
        return ColourTheme::Dark;
    }
    return ColourTheme::System;
}

Qt::ColorScheme applyColourTheme(ColourTheme theme) {
    watchColourScheme();
    QStyleHints* hints = QGuiApplication::styleHints();
    if (g_fallbackActive) {
        // An empty palette resolves to the platform's own again.
        QApplication::setPalette(QPalette());
        g_fallbackActive = false;
        repolishStyleSheetWidgets();
    }
    if (theme == ColourTheme::System) {
        hints->unsetColorScheme();
        return hints->colorScheme();
    }
    const Qt::ColorScheme wanted =
        theme == ColourTheme::Light ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark;
    hints->setColorScheme(wanted);
    if (hints->colorScheme() != wanted) {
        // The platform ignored the request (Qt switches the scheme synchronously where it can).
        QApplication::setPalette(fallbackPalette(wanted));
        g_fallbackActive = true;
        repolishStyleSheetWidgets();
    }
    return wanted;
}

bool colourThemeFallbackActive() { return g_fallbackActive; }

QPalette fallbackPalette(Qt::ColorScheme scheme) {
    const PaletteColours c = scheme == Qt::ColorScheme::Dark ? darkColours() : lightColours();
    QPalette palette;
    for (const QPalette::ColorGroup group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        const bool disabled = group == QPalette::Disabled;
        palette.setColor(group, QPalette::Window, c.window);
        palette.setColor(group, QPalette::WindowText, disabled ? c.disabledText : c.windowText);
        palette.setColor(group, QPalette::Base, disabled ? c.window : c.base);
        palette.setColor(group, QPalette::AlternateBase, c.alternateBase);
        palette.setColor(group, QPalette::Text, disabled ? c.disabledText : c.text);
        palette.setColor(group, QPalette::Button, c.button);
        palette.setColor(group, QPalette::ButtonText, disabled ? c.disabledText : c.buttonText);
        palette.setColor(group, QPalette::BrightText, disabled ? c.disabledText : c.windowText);
        palette.setColor(group, QPalette::Highlight, disabled ? c.mid : c.highlight);
        palette.setColor(group, QPalette::HighlightedText, c.highlightedText);
        palette.setColor(group, QPalette::PlaceholderText, c.placeholder);
        palette.setColor(group, QPalette::Link, c.link);
        palette.setColor(group, QPalette::LinkVisited, c.linkVisited);
        palette.setColor(group, QPalette::ToolTipBase, c.button);
        palette.setColor(group, QPalette::ToolTipText, c.buttonText);
        palette.setColor(group, QPalette::Light, c.light);
        palette.setColor(group, QPalette::Midlight, c.midlight);
        palette.setColor(group, QPalette::Mid, c.mid);
        palette.setColor(group, QPalette::Dark, c.dark);
        palette.setColor(group, QPalette::Shadow, c.shadow);
        palette.setColor(group, QPalette::Accent, c.highlight);
    }
    return palette;
}

QColor calmFill(const QPalette& palette, QPalette::ColorGroup group, QPalette::ColorRole background,
                QPalette::ColorRole text) {
    const QColor base = palette.color(group, background);
    const QColor accent = palette.color(group, QPalette::Highlight);
    const QColor ink = palette.color(group, text);
    constexpr int kSteps = 7; // from kCalmTintShare down to none, in equal steps
    QColor tint = base;
    for (int step = 0; step <= kSteps; ++step) {
        const double share = kCalmTintShare * (kSteps - step) / kSteps;
        tint = QColor::fromRgbF(base.redF() + (accent.redF() - base.redF()) * share,
                                base.greenF() + (accent.greenF() - base.greenF()) * share,
                                base.blueF() + (accent.blueF() - base.blueF()) * share);
        if (contrastRatio(ink, tint) >= 4.5 && contrastRatio(tint, base) <= kCalmTintMostContrast) {
            break;
        }
    }
    return tint;
}

QColor accentIndicator(const QPalette& palette, QPalette::ColorGroup group,
                       std::initializer_list<QColor> against) {
    const auto worst = [&against](const QColor& colour) {
        double lowest = 21.0;
        for (const QColor& other : against) {
            lowest = std::min(lowest, contrastRatio(colour, other));
        }
        return lowest;
    };
    QColor accent = palette.color(group, QPalette::Highlight).toHsl();
    // Away from the surroundings: darker when black contrasts with them more than white does.
    double blackTotal = 0.0;
    double whiteTotal = 0.0;
    for (const QColor& other : against) {
        blackTotal += contrastRatio(other, QColor(Qt::black));
        whiteTotal += contrastRatio(other, QColor(Qt::white));
    }
    const float direction = blackTotal >= whiteTotal ? -1.0f : 1.0f;
    for (int step = 0; step < 20 && worst(accent) < 3.0; ++step) {
        accent.setHslF(accent.hslHueF(), accent.hslSaturationF(),
                       std::clamp(accent.lightnessF() + direction * 0.05f, 0.0f, 1.0f));
    }
    const QColor result = accent.toRgb();
    if (worst(result) >= 3.0) {
        return result;
    }
    return worst(QColor(Qt::black)) >= worst(QColor(Qt::white)) ? QColor(Qt::black) : QColor(Qt::white);
}

} // namespace cumadh::app
