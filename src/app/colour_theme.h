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

#include <QPalette>
#include <QString>
#include <Qt>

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

} // namespace cumadh::app
