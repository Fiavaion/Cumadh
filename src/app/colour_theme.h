#pragma once

// The colour theme preference (PRD M6 "Preferences: tablet API choice, colour theme, units";
// MUDBOX_PARITY §1 lists the Preferences tabs but specifies no theme: a Cumadh setting, on
// Preferences > General).
//
// System follows the operating system's light or dark setting; Light and Dark override it,
// for the whole application and at once (no restart). They are applied as Qt's colour
// scheme request (QStyleHints::setColorScheme), which the Windows 11, macOS and recent
// Linux platform themes honour with their own palettes, so native widgets, Cumadh's custom
// drawn ones (which take their colours from the palette: curve editor, pressure graph, UV
// layout, check indicators, item selection) and dialogs all follow. Where the platform
// ignores the request, Cumadh sets a palette of its own instead (fallbackPalette), whose text
// and controls meet WCAG 2.2 AA (.claude/rules/accessibility.md).
//
// The 3D viewport is not themed: its background (render::kBackgroundColor, a dark slate)
// and its overlays stay the same in every theme, as in Mudbox and other sculpting tools,
// so the model's shading, the freeze and stencil overlays and the golden images do not
// change with the interface.

#include <QColor>
#include <QPalette>
#include <QString>
#include <Qt>

#include <initializer_list>

namespace cumadh::app {

enum class ColourTheme {
    System, // the operating system's light or dark setting (the default)
    Light,
    Dark,
};

// The id stored in preferences.ini ("system", "light", "dark"); an unknown id is System.
QString colourThemeId(ColourTheme theme);
ColourTheme colourThemeFromId(const QString& id);

// Applies `theme` to the running application (needs a QApplication). Returns the scheme in
// effect afterwards (for System, whatever the platform reports, possibly Unknown).
Qt::ColorScheme applyColourTheme(ColourTheme theme);

// True while Cumadh's own palette stands in for a platform that ignored the request.
bool colourThemeFallbackActive();

// Cumadh's palette for `scheme` (Light or Dark) where the platform does not switch its own:
// text 4.5:1 or more against its background in every active and inactive role, the
// selection's text against the selection likewise, and the selection 3:1 against the base.
QPalette fallbackPalette(Qt::ColorScheme scheme);

// Calm selection and active state (UI overhaul P10): a selected list row or an active tool tile
// is a muted tint of the accent with the ordinary text colour on it, marked by a bar or border in
// the accent (a shape, so not by colour alone), not a full saturated fill with inverted text.
//
// The tint: `background` (a palette role: Base for lists, Window for tiles) mixed with the
// palette's Highlight, as strongly as keeps `text` (a role) at 4.5:1 or more on it. Never more
// than kCalmTintShare of the accent, so it stays a tint.
inline constexpr double kCalmTintShare = 0.25;
// ...and it stays faint: at most this contrast with the background it tints (the indicator carries
// the 3:1, the tint only says "this row" softly).
inline constexpr double kCalmTintMostContrast = 2.0;
QColor calmFill(const QPalette& palette, QPalette::ColorGroup group, QPalette::ColorRole background,
                QPalette::ColorRole text);

// The accent for a selection bar or an active border: Highlight, made darker or lighter only as far
// as needed to reach 3:1 against every colour in `against` (the surroundings it sits on and next
// to). Where no hue can (the accent against a pair of colours far apart), black or white, whichever
// does better.
QColor accentIndicator(const QPalette& palette, QPalette::ColorGroup group,
                       std::initializer_list<QColor> against);

} // namespace cumadh::app
