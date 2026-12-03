#pragma once

// The Properties panel (MUDBOX_PARITY §1 "Properties (right)"; docs/design/ui-overhaul.md option
// A, slice S2): every setting of the active tool, and nothing else, in one place at the top of
// the right column. Before it, one brush's settings were spread over six panels (owner hand test
// 2026-12-03).
//
// The panel follows the active tool: the current sculpt brush in sculpt mode, the current paint
// brush in paint mode (its title says which, with the brush's name). Its sections, each with a
// header button that shows or hides it (collapsible_section.h; remembered in preferences.ini):
//
//   Brush     in sculpt mode the brush preset button (the preset the brush was last given, which
//             opens the presets library as a popup), Size, Strength, Dab spacing and, in paint mode, the
//             colour, swatches, channel and the paint brush's own options (properties/brush_section.h)
//             expanded
//   Stamp     the brush's stamp as a thumbnail button, and its options (stamp_section.h) expanded
//   Stencil   the active stencil as a thumbnail button, and its options      collapsed
//   Falloff   the falloff and pressure curves (falloff_section.h)            expanded
//   Stroke    Steady stroke, String length, Stroke smoothing                 collapsed
//   Mirror    the symmetry controls (symmetry_panel.h)                       collapsed
//
// The sections scroll in one vertical scroll area that keeps the focused control in view, so a
// short window never clips them. The libraries stay in the tool tray: pressing the Stamp, Stencil
// or brush preset button asks for them as a popup at the button (chooseStampRequested,
// chooseStencilRequested, choosePresetRequested; library_popup.h). The Alt letter of a control in a
// collapsed section expands the section and focuses the control (keepMnemonicsWhenCollapsed). Every
// control is a Tab stop with an accessible name; keys without Ctrl or Alt stay with the focused
// control (widget_keys.h).

#include <QDockWidget>

class QAction;
class QScrollArea;

namespace cumadh::app {

class AlphaShelf;
class BrushPresets;
class BrushSection;
class CollapsibleSection;
class FalloffSection;
class PaintController;
class StampSection;
class StencilController;
class StencilSection;
class StrokeController;
class StrokeSection;

class PropertiesDock final : public QDockWidget {
    Q_OBJECT

  public:
    enum class Section { Brush, Stamp, Stencil, Falloff, Stroke, Mirror };
    static constexpr int kSectionCount = 6;

    struct Sources {
        StrokeController* strokes = nullptr;
        PaintController* paint = nullptr;
        AlphaShelf* stamps = nullptr;
        AlphaShelf* stencils = nullptr;
        BrushPresets* presets = nullptr;
        StencilController* stencil = nullptr;
        QAction* showStencil = nullptr;      // the checkable Show Stencil command (§8 Q)
        QAction* transformStencil = nullptr; // Transform Stencil (§8 S), whose key a hint names
        QAction* setUpChannel = nullptr;     // Paint > Set Up Channel
        QWidget* mirror = nullptr;           // the Mirror controls (SymmetryPanel), reparented
    };

    PropertiesDock(const Sources& sources, QWidget* parent);

    CollapsibleSection* section(Section which) const { return m_sections[static_cast<int>(which)]; }
    BrushSection* brush() const { return m_brush; }
    StampSection* stamp() const { return m_stamp; }
    StencilSection* stencil() const { return m_stencil; }
    FalloffSection* falloff() const { return m_falloff; }
    StrokeSection* stroke() const { return m_stroke; }

    // Expands `which` and puts the keyboard focus on its first control after the header (the panel
    // must be on screen: dock_panels.h showPanel first).
    void focusSection(Section which);

  signals:
    void chooseStampRequested();
    void chooseStencilRequested();
    void choosePresetRequested();

  private:
    void updateTitle();
    // The Alt letters of a collapsed section's controls expand it and focus the control.
    void keepMnemonicsWhenCollapsed();

    StrokeController* m_strokes;
    PaintController* m_paint;
    QScrollArea* m_scroll = nullptr;
    BrushSection* m_brush = nullptr;
    StampSection* m_stamp = nullptr;
    StencilSection* m_stencil = nullptr;
    FalloffSection* m_falloff = nullptr;
    StrokeSection* m_stroke = nullptr;
    CollapsibleSection* m_sections[kSectionCount] = {};
};

} // namespace cumadh::app
