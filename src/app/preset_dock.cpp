#include "app/preset_dock.h"

#include "app/brush_presets.h"
#include "app/library_view.h"
#include "app/scroll_focus.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"
#include "sculpt/stroke_fixture.h"

#include <QFileDialog>
#include <QGridLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <cmath>

namespace cumadh::app {
namespace {

// The preset's picture: its falloff (MUDBOX_PARITY §4) as a profile across the brush, light on
// dark like the alpha pictures, at twice the tile's size for scaled screens.
QImage falloffPicture(const sculpt::FalloffCurve& falloff) {
    constexpr int side = 2 * LibraryView::kPictureSize;
    QImage picture(side, side, QImage::Format_RGB32);
    picture.fill(QColor(0x30, 0x30, 0x30));
    QPainter painter(&picture);
    const int baseline = side * 7 / 8;
    const int height = side * 5 / 8;
    for (int x = 0; x < side; ++x) {
        const float across = std::abs((static_cast<float>(x) + 0.5f) / side * 2.0f - 1.0f); // 0 centre
        const int top = baseline - static_cast<int>(std::lround(falloff.evaluate(across) * height));
        painter.fillRect(x, top, 1, baseline - top, QColor(0xd8, 0xd8, 0xd8));
    }
    return picture;
}

LibraryItem presetItem(const sculpt::BrushPreset& preset, bool user) {
    LibraryItem item;
    item.name = QString::fromStdString(preset.name);
    const QString brush = sculpt::brushKindFromId(preset.brush)
                              ? brushName(*sculpt::brushKindFromId(preset.brush))
                              : QString::fromStdString(preset.brush);
    item.text = user ? PresetDock::tr("%1 (yours)").arg(item.name) : item.name;
    item.description =
        user ? PresetDock::tr("Your preset, for the %1 brush").arg(brush) : PresetDock::tr("Default preset");
    item.tags = {brush, user ? PresetDock::tr("yours") : PresetDock::tr("default")};
    item.picture = falloffPicture(preset.falloff);
    return item;
}

} // namespace

PresetDock::PresetDock(BrushPresets* presets, StrokeController* strokes, QWidget* parent)
    : QDockWidget(tr("Brush Presets"), parent), m_presets(presets), m_strokes(strokes) {
    setObjectName(QStringLiteral("dock.brushPresets"));
    auto* contents = new QWidget(this);
    m_store = new LibraryStore(QStringLiteral("library/brushPresets"), this);
    m_library = new LibraryView(m_store, tr("Brush presets"), contents);
    m_load = new QPushButton(tr("Load"), contents);
    m_load->setToolTip(tr("Make the chosen preset the settings of its brush, and use that brush"));
    m_save = new QPushButton(tr("Save Current Brush…"), contents);
    m_save->setToolTip(tr("Save the current brush's settings as a new preset"));
    m_delete = new QPushButton(tr("Delete"), contents);
    m_delete->setToolTip(tr("Delete the chosen preset (only your own presets can be deleted)"));
    m_export = new QPushButton(tr("Export…"), contents);
    m_export->setToolTip(tr("Write the chosen preset to a JSON file"));
    m_import = new QPushButton(tr("Import…"), contents);
    m_import->setToolTip(tr("Add a preset from a JSON file to your presets"));
    m_load->setObjectName(QStringLiteral("presets.load"));
    m_save->setObjectName(QStringLiteral("presets.save"));
    m_delete->setObjectName(QStringLiteral("presets.delete"));
    m_export->setObjectName(QStringLiteral("presets.export"));
    m_import->setObjectName(QStringLiteral("presets.import"));

    auto* buttons = new QGridLayout;
    buttons->addWidget(m_load, 0, 0);
    buttons->addWidget(m_save, 0, 1);
    buttons->addWidget(m_delete, 1, 0);
    buttons->addWidget(m_export, 1, 1);
    buttons->addWidget(m_import, 2, 0);
    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_library, 1);
    layout->addLayout(buttons);
    setWidget(scrollingPanel(contents)); // narrow windows: scrolls, not as wide as its buttons

    connect(m_library, &LibraryView::currentChanged, this, &PresetDock::updateButtons);
    connect(m_library, &LibraryView::chosen, this, [this] { loadCurrent(); }); // Enter, double click
    connect(m_load, &QPushButton::clicked, this, [this] { loadCurrent(); });
    connect(m_save, &QPushButton::clicked, this, &PresetDock::saveCurrentBrush);
    connect(m_delete, &QPushButton::clicked, this, &PresetDock::deleteCurrent);
    connect(m_export, &QPushButton::clicked, this, &PresetDock::exportCurrent);
    connect(m_import, &QPushButton::clicked, this, &PresetDock::importFile);
    connect(m_presets, &BrushPresets::changed, this, &PresetDock::fill);
    connect(m_strokes, &StrokeController::settingsChanged, this, &PresetDock::syncInUse);
    fill();
    keepKeysForWidgets(contents);
}

void PresetDock::fill() {
    const QString current = currentName();
    std::vector<LibraryItem> items;
    for (const sculpt::BrushPreset& preset : m_presets->defaults().presets) {
        items.push_back(presetItem(preset, false));
    }
    for (const sculpt::BrushPreset& preset : m_presets->user().presets) {
        items.push_back(presetItem(preset, true));
    }
    m_library->setItems(std::move(items));
    syncInUse();
    if (!m_library->setCurrentName(current) && !m_library->hasCurrent() && !m_library->items().empty()) {
        m_library->setCurrentName(m_library->items().front().name);
    }
    updateButtons();
}

void PresetDock::syncInUse() {
    // The preset the current sculpt brush was last given (StrokeController::applyPreset keeps its
    // name), if it is still in the library.
    const QString name = QString::fromStdString(m_strokes->preset(m_strokes->brush()).name);
    m_library->setInUse(m_presets->find(name) != nullptr ? name : QString());
}

QString PresetDock::currentName() const { return m_library->currentName(); }

void PresetDock::updateButtons() {
    const QString name = currentName();
    m_load->setEnabled(!name.isEmpty());
    m_export->setEnabled(!name.isEmpty());
    m_delete->setEnabled(m_presets->isUser(name));
}

bool PresetDock::load(const QString& name) {
    // From the store, not the grid: the tray's search may hide the preset.
    const sculpt::BrushPreset* preset = m_presets->find(name);
    if (preset == nullptr || !m_strokes->applyPreset(*preset)) {
        return false;
    }
    m_library->setCurrentName(name); // the tray follows if it shows the preset
    emit message(tr("Loaded the brush preset “%1”").arg(name));
    return true;
}

bool PresetDock::loadCurrent() { return load(currentName()); }

void PresetDock::saveCurrentBrush() {
    const sculpt::BrushPreset& current = m_strokes->preset(m_strokes->brush());
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Save Brush Preset"), tr("Name of the new preset:"),
                                               QLineEdit::Normal, QString::fromStdString(current.name), &ok);
    if (!ok || name.trimmed().isEmpty()) {
        return;
    }
    QString error;
    const std::optional<QString> given = m_presets->save(current, name, &error);
    if (!given) {
        QMessageBox::warning(this, tr("Save Brush Preset"),
                             tr("The preset could not be saved: %1").arg(error));
        return;
    }
    m_library->setCurrentName(*given);
    emit message(tr("Saved the brush preset “%1”").arg(*given));
}

void PresetDock::deleteCurrent() {
    const QString name = currentName();
    if (!m_presets->isUser(name) ||
        QMessageBox::question(this, tr("Delete Brush Preset"), tr("Delete your preset “%1”?").arg(name)) !=
            QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_presets->remove(name, &error)) {
        QMessageBox::warning(this, tr("Delete Brush Preset"), error);
    }
}

void PresetDock::exportCurrent() {
    const QString name = currentName();
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export Brush Preset"), name + QStringLiteral(".json"), tr("Brush presets (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    QString error;
    if (!m_presets->exportPreset(name, file, &error)) {
        QMessageBox::warning(this, tr("Export Brush Preset"),
                             tr("The preset could not be written: %1").arg(error));
    }
}

void PresetDock::importFile() {
    const QString file = QFileDialog::getOpenFileName(this, tr("Import Brush Preset"), QString(),
                                                      tr("Brush presets (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    QString error;
    const std::optional<QString> given = m_presets->importPreset(file, &error);
    if (!given) {
        QMessageBox::warning(this, tr("Import Brush Preset"),
                             tr("The preset could not be read: %1").arg(error));
        return;
    }
    emit message(tr("Imported the brush preset “%1”").arg(*given));
}

} // namespace cumadh::app
