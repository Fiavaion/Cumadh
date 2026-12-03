#pragma once

// The Brush Presets panel (PRD M3 "Brush presets: save/load/export as JSON; default
// library matching Mudbox names"; brush_presets.h).
//
//   library   the default presets under the MUDBOX_PARITY §3 brush names, then yours ("(yours)"
//             after the name, in words, not colour), as a grid with search (names, the brush's
//             name), Favourites and Recent (library_view.h); each picture is the preset's falloff
//             profile. The preset the current brush was last given carries the tick
//   Load      makes the current preset the settings of its brush and that brush current
//             (also Enter or a double click on a picture); a single click only picks it for the
//             buttons
//   Save Current Brush…   saves the current brush's settings (size, strength, falloff,
//             pressure, stroke, stamp) under a name you give
//   Delete    deletes one of your presets (after asking); default ones cannot be deleted
//   Export…   writes the chosen preset to a JSON file
//   Import…   reads a JSON preset file into your presets
//
// The Properties panel's Brush section opens the same library as a popup (library_popup.h).
// Every control is a Tab stop with a name; keys without Ctrl or Alt stay with the
// focused control (widget_keys.h).

#include <QDockWidget>

class QPushButton;

namespace cumadh::app {

class BrushPresets;
class LibraryStore;
class LibraryView;
class StrokeController;

class PresetDock final : public QDockWidget {
    Q_OBJECT

  public:
    PresetDock(BrushPresets* presets, StrokeController* strokes, QWidget* parent);

    LibraryView* library() const { return m_library; }
    // The name of the current preset in the grid (empty if none).
    QString currentName() const;
    // Loads the current preset into its brush (the Load button). False if none.
    bool loadCurrent();
    // Makes `name` the current preset and loads it (a choice in the popup). False if unknown.
    bool load(const QString& name);

  signals:
    void message(const QString& text);

  private:
    void fill();
    void updateButtons();
    void syncInUse();
    void saveCurrentBrush();
    void deleteCurrent();
    void exportCurrent();
    void importFile();

    BrushPresets* m_presets;
    StrokeController* m_strokes;
    LibraryStore* m_store = nullptr;
    LibraryView* m_library = nullptr;
    QPushButton* m_load = nullptr;
    QPushButton* m_save = nullptr;
    QPushButton* m_delete = nullptr;
    QPushButton* m_export = nullptr;
    QPushButton* m_import = nullptr;
};

} // namespace cumadh::app
