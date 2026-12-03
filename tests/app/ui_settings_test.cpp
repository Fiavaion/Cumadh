// The interface settings that need no main window (src/app cumadh_ui_settings; PRD M6
// "Preferences: tablet API choice, colour theme, units"): length units and the fields that
// show lengths, and the colour theme with its fallback palettes' WCAG 2.2 contrast.

#include "app/colour_contrast.h"
#include "app/colour_theme.h"
#include "app/length_spin_box.h"
#include "app/length_units.h"

#include <QApplication>
#include <QLabel>
#include <QOperatingSystemVersion>
#include <QPalette>
#include <QStyleHints>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <bit>
#include <cstdint>
#include <utility>
#include <vector>

using namespace cumadh::app;
using Catch::Matchers::WithinRel;

namespace {

// Puts the application's unit back when a test ends.
struct UnitGuard {
    ~UnitGuard() { LengthUnits::instance().setUnit(LengthUnit::Centimetres); }
};

void settle() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
}

} // namespace

TEST_CASE("Length units: scene centimetres shown and typed in each unit", "[ui-settings]") {
    CHECK(centimetresPer(LengthUnit::Centimetres) == 1.0);
    CHECK(centimetresPer(LengthUnit::Millimetres) == 0.1);
    CHECK(centimetresPer(LengthUnit::Metres) == 100.0);
    CHECK(centimetresPer(LengthUnit::Inches) == 2.54);
    CHECK_THAT(toDisplayLength(2.54, LengthUnit::Inches), WithinRel(1.0, 1e-12));
    CHECK_THAT(toDisplayLength(1.5, LengthUnit::Millimetres), WithinRel(15.0, 1e-12));
    CHECK_THAT(toDisplayLength(250.0, LengthUnit::Metres), WithinRel(2.5, 1e-12));
    for (const LengthUnit unit : kLengthUnits) {
        for (const double length : {0.0001, 0.0123456, 1.0, 37.25, 12345.678}) {
            CHECK_THAT(fromDisplayLength(toDisplayLength(length, unit), unit), WithinRel(length, 1e-12));
        }
        CHECK(lengthUnitFromId(lengthUnitId(unit)) == unit);
        CHECK_FALSE(lengthUnitSuffix(unit).trimmed().isEmpty());
        CHECK_FALSE(lengthUnitName(unit).isEmpty());
    }
    CHECK(lengthUnitFromId(QStringLiteral("furlong")) == LengthUnit::Centimetres);
    CHECK(lengthUnitFromId(QString()) == LengthUnit::Centimetres);
    CHECK(displayDecimals(4, LengthUnit::Centimetres) == 4);
    CHECK(displayDecimals(4, LengthUnit::Millimetres) == 3);
    CHECK(displayDecimals(0, LengthUnit::Millimetres) == 0);
    CHECK(displayDecimals(4, LengthUnit::Metres) == 6);
    CHECK(displayDecimals(4, LengthUnit::Inches) == 4);
}

TEST_CASE("Length field: shown in the chosen unit, the stored length never rounded", "[ui-settings]") {
    const UnitGuard guard;
    LengthUnits::instance().setUnit(LengthUnit::Centimetres);
    LengthSpinBox box(0.0001, 1.0e6, 4);
    std::vector<double> edits;
    QObject::connect(&box, &LengthSpinBox::lengthChanged,
                     [&edits](double edited) { edits.push_back(edited); });
    const double length = 1.23456789;
    box.setLength(length);
    CHECK(edits.empty()); // setLength is not an edit
    CHECK(box.value() == 1.2346);
    CHECK(box.suffix() == lengthUnitSuffix(LengthUnit::Centimetres));

    LengthUnits::instance().setUnit(LengthUnit::Millimetres);
    CHECK(box.unit() == LengthUnit::Millimetres);
    CHECK(box.decimals() == 3);
    CHECK(box.value() == 12.346);
    CHECK(box.suffix() == lengthUnitSuffix(LengthUnit::Millimetres));
    CHECK_THAT(box.maximum(), WithinRel(1.0e7, 1e-12));
    LengthUnits::instance().setUnit(LengthUnit::Metres);
    CHECK(box.value() == 0.012346);
    LengthUnits::instance().setUnit(LengthUnit::Inches);
    CHECK(box.value() == 0.4861);
    LengthUnits::instance().setUnit(LengthUnit::Centimetres);
    CHECK(edits.empty()); // changing the unit is not an edit either
    // Bit for bit: the display's rounding never reached the stored length.
    CHECK(std::bit_cast<uint64_t>(box.length()) == std::bit_cast<uint64_t>(length));

    // Typed values are in the shown unit and stored in centimetres.
    LengthUnits::instance().setUnit(LengthUnit::Millimetres);
    box.setValue(5.0);
    REQUIRE(edits.size() == 1);
    CHECK_THAT(edits.front(), WithinRel(0.5, 1e-12));
    CHECK_THAT(box.length(), WithinRel(0.5, 1e-12));
    LengthUnits::instance().setUnit(LengthUnit::Inches);
    box.setValue(2.0);
    CHECK_THAT(box.length(), WithinRel(5.08, 1e-12));

    // A field made while another unit is in effect starts in it.
    LengthSpinBox inInches(0.0, 100.0, 2);
    CHECK(inInches.unit() == LengthUnit::Inches);
    CHECK(inInches.suffix() == lengthUnitSuffix(LengthUnit::Inches));
}

TEST_CASE("Colour theme: ids", "[ui-settings]") {
    for (const ColourTheme theme : {ColourTheme::System, ColourTheme::Light, ColourTheme::Dark}) {
        CHECK(colourThemeFromId(colourThemeId(theme)) == theme);
    }
    CHECK(colourThemeFromId(QStringLiteral("purple")) == ColourTheme::System);
}

TEST_CASE("Colour theme: the fallback palettes meet WCAG 2.2 AA", "[ui-settings]") {
    for (const Qt::ColorScheme scheme : {Qt::ColorScheme::Light, Qt::ColorScheme::Dark}) {
        const QPalette palette = fallbackPalette(scheme);
        INFO((scheme == Qt::ColorScheme::Dark ? "dark" : "light"));
        for (const QPalette::ColorGroup group : {QPalette::Active, QPalette::Inactive}) {
            const auto ratio = [&](QPalette::ColorRole a, QPalette::ColorRole b) {
                return contrastRatio(palette.color(group, a), palette.color(group, b));
            };
            CHECK(ratio(QPalette::Text, QPalette::Base) >= 4.5);
            CHECK(ratio(QPalette::Text, QPalette::AlternateBase) >= 4.5);
            CHECK(ratio(QPalette::WindowText, QPalette::Window) >= 4.5);
            CHECK(ratio(QPalette::ButtonText, QPalette::Button) >= 4.5);
            CHECK(ratio(QPalette::HighlightedText, QPalette::Highlight) >= 4.5);
            CHECK(ratio(QPalette::PlaceholderText, QPalette::Base) >= 4.5);
            CHECK(ratio(QPalette::ToolTipText, QPalette::ToolTipBase) >= 4.5);
            CHECK(ratio(QPalette::Link, QPalette::Base) >= 4.5);
            CHECK(ratio(QPalette::Highlight, QPalette::Base) >= 3.0); // the selection is seen
            CHECK(ratio(QPalette::Mid, QPalette::Window) >= 3.0);     // control outlines
        }
        // Disabled text is exempt from WCAG's ratios; still kept readable.
        CHECK(contrastRatio(palette.color(QPalette::Disabled, QPalette::WindowText),
                            palette.color(QPalette::Disabled, QPalette::Window)) >= 4.5);
        const bool dark = relativeLuminance(palette.color(QPalette::Window)) < 0.2;
        CHECK(dark == (scheme == Qt::ColorScheme::Dark));
    }
}

TEST_CASE("Colour theme: the calm selection keeps 4.5:1 text and a 3:1 indicator", "[ui-settings]") {
    // The shipped fallback palettes, and the accents a system theme can bring: a saturated red,
    // a yellow of high contrast, a pale one and a near-black one, on both backgrounds.
    struct Case {
        QPalette palette;
        const char* name;
    };
    std::vector<Case> cases;
    for (const Qt::ColorScheme scheme : {Qt::ColorScheme::Light, Qt::ColorScheme::Dark}) {
        const char* schemeName = scheme == Qt::ColorScheme::Dark ? "dark" : "light";
        cases.push_back({fallbackPalette(scheme), schemeName});
        for (const QColor accent :
             {QColor(0xe8, 0x11, 0x23), QColor(0xff, 0xff, 0x00), QColor(0xf2, 0xf2, 0xff),
              QColor(0x05, 0x05, 0x20), QColor(0x00, 0x78, 0xd4)}) {
            QPalette palette = fallbackPalette(scheme);
            palette.setColor(QPalette::Highlight, accent);
            cases.push_back({palette, schemeName});
        }
    }
    for (const Case& c : cases) {
        for (const QPalette::ColorGroup group : {QPalette::Active, QPalette::Inactive}) {
            const std::pair<QPalette::ColorRole, QPalette::ColorRole> surfaces[] = {
                {QPalette::Base, QPalette::Text}, {QPalette::Window, QPalette::WindowText}};
            for (const auto& [background, text] : surfaces) {
                const QColor base = c.palette.color(group, background);
                const QColor accent = c.palette.color(group, QPalette::Highlight);
                INFO(c.name << ", accent " << accent.name().toStdString() << " on "
                            << base.name().toStdString());
                const QColor tint = calmFill(c.palette, group, background, text);
                CHECK(contrastRatio(c.palette.color(group, text), tint) >= 4.5);
                // A tint, never the accent itself.
                CHECK(tint != accent);
                CHECK(contrastRatio(tint, base) <= kCalmTintMostContrast);
                const QColor indicator = accentIndicator(c.palette, group, {base, tint});
                CHECK(contrastRatio(indicator, base) >= 3.0);
                CHECK(contrastRatio(indicator, tint) >= 3.0);
            }
        }
    }
}

TEST_CASE("Colour theme: Light and Dark change the application's palette at once", "[ui-settings]") {
    applyColourTheme(ColourTheme::Dark);
    settle();
    QPalette palette = QApplication::palette();
#ifdef Q_OS_WIN
    // Before Windows 11 (the CI runner is Windows Server 2022) Qt reports the Dark scheme but
    // the native style keeps its light palette: TD-081. Windows 11 is the PRD's target.
    const bool darkPalette = QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11;
#else
    const bool darkPalette = true;
#endif
    if (darkPalette) {
        CHECK(relativeLuminance(palette.color(QPalette::Window)) < 0.2);
    }
    CHECK(contrastRatio(palette.color(QPalette::WindowText), palette.color(QPalette::Window)) >= 4.5);
    CHECK(contrastRatio(palette.color(QPalette::Text), palette.color(QPalette::Base)) >= 4.5);
#ifdef Q_OS_WIN
    // Windows 11 switches its own palette: Cumadh's stand-in is not needed.
    CHECK(QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    CHECK_FALSE(colourThemeFallbackActive());
#endif

    applyColourTheme(ColourTheme::Light);
    settle();
    palette = QApplication::palette();
    CHECK(relativeLuminance(palette.color(QPalette::Window)) > 0.5);
    CHECK(contrastRatio(palette.color(QPalette::WindowText), palette.color(QPalette::Window)) >= 4.5);
    CHECK(contrastRatio(palette.color(QPalette::Text), palette.color(QPalette::Base)) >= 4.5);

    applyColourTheme(ColourTheme::System);
    settle();
    CHECK_FALSE(colourThemeFallbackActive());
}

TEST_CASE("Colour theme: widgets with a style sheet take the new palette", "[ui-settings]") {
    // As widget_keys.h's keyboard-readable labels: polished under one theme, then switched.
    applyColourTheme(ColourTheme::Dark);
    settle();
    QWidget panel;
    QLabel label(QStringLiteral("Mirror off"), &panel); // a child, as in the panels
    label.setStyleSheet(QStringLiteral("QLabel { border: 2px solid transparent; padding: 1px; }"
                                       "QLabel:focus { border-color: palette(highlight); }"));
    panel.show();
    settle();
    CHECK(contrastRatio(label.palette().color(QPalette::WindowText),
                        QApplication::palette().color(QPalette::Window)) >= 4.5);
    for (const ColourTheme theme : {ColourTheme::Light, ColourTheme::Dark, ColourTheme::Light}) {
        applyColourTheme(theme);
        settle();
        INFO(colourThemeId(theme).toStdString());
        CHECK(contrastRatio(label.palette().color(QPalette::WindowText),
                            QApplication::palette().color(QPalette::Window)) >= 4.5);
    }
    applyColourTheme(ColourTheme::System);
    settle();
}
