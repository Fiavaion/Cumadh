#pragma once

// The Brush Presets panel (PRD M3 "Brush presets: save/load/export as JSON; default
// library matching Mudbox names"; brush_presets.h).
//
//   list      the default presets under the MUDBOX_PARITY §3 brush names, then yours
//             ("(yours)" after the name, in words, not colour)
//   Load      makes the chosen preset the settings of its brush and that brush current
//             (also Enter or a double click on a row)
//   Save Current Brush…   saves the current brush's settings (size, strength, falloff,
//             pressure, stroke, stamp) under a name you give
//   Delete    deletes one of your presets (after asking); default ones cannot be deleted
//   Export…   writes the chosen preset to a JSON file
//   Import…   reads a JSON preset file into your presets
//
// Every control is a Tab stop with a name; keys without Ctrl or Alt stay with the
// focused control (widget_keys.h).

#include <QDockWidget>

class QListWidget;
class QPushButton;

namespace cumadh::app {

class BrushPresets;
class StrokeController;

class PresetDock final : public QDockWidget {
    Q_OBJECT

  public:
    PresetDock(BrushPresets* presets, StrokeController* strokes, QWidget* parent);

    QListWidget* list() const { return m_list; }
    // The name of the preset in the current row (empty if none).
    QString currentName() const;
    // Loads the current row's preset into its brush (the Load button). False if none.
    bool loadCurrent();

  signals:
    void message(const QString& text);

  private:
    void fill();
    void updateButtons();
    void saveCurrentBrush();
    void deleteCurrent();
    void exportCurrent();
    void importFile();

    BrushPresets* m_presets;
    StrokeController* m_strokes;
    QListWidget* m_list = nullptr;
    QPushButton* m_load = nullptr;
    QPushButton* m_save = nullptr;
    QPushButton* m_delete = nullptr;
    QPushButton* m_export = nullptr;
    QPushButton* m_import = nullptr;
};

} // namespace cumadh::app
