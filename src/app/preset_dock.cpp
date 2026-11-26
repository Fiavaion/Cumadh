#include "app/preset_dock.h"

#include "app/brush_presets.h"
#include "app/item_delegate.h"
#include "app/scroll_focus.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"

#include <QFileDialog>
#include <QGridLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

constexpr int kNameRole = Qt::UserRole;

} // namespace

PresetDock::PresetDock(BrushPresets* presets, StrokeController* strokes, QWidget* parent)
    : QDockWidget(tr("Brush Presets"), parent), m_presets(presets), m_strokes(strokes) {
    setObjectName(QStringLiteral("dock.brushPresets"));
    auto* contents = new QWidget(this);
    m_list = new QListWidget(contents);
    m_list->setAccessibleName(tr("Brush presets"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    installItemDelegate(m_list); // a visible selection and focus frame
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
    layout->addWidget(m_list, 1);
    layout->addLayout(buttons);
    setWidget(scrollingPanel(contents)); // narrow windows: scrolls, not as wide as its buttons

    connect(m_list, &QListWidget::currentRowChanged, this, &PresetDock::updateButtons);
    connect(m_list, &QListWidget::itemActivated, this, [this] { loadCurrent(); }); // Enter, double click
    connect(m_load, &QPushButton::clicked, this, [this] { loadCurrent(); });
    connect(m_save, &QPushButton::clicked, this, &PresetDock::saveCurrentBrush);
    connect(m_delete, &QPushButton::clicked, this, &PresetDock::deleteCurrent);
    connect(m_export, &QPushButton::clicked, this, &PresetDock::exportCurrent);
    connect(m_import, &QPushButton::clicked, this, &PresetDock::importFile);
    connect(m_presets, &BrushPresets::changed, this, &PresetDock::fill);
    fill();
    keepKeysForWidgets(contents);
}

void PresetDock::fill() {
    const QString current = currentName();
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        for (const sculpt::BrushPreset& preset : m_presets->defaults().presets) {
            auto* item = new QListWidgetItem(QString::fromStdString(preset.name), m_list);
            item->setData(kNameRole, QString::fromStdString(preset.name));
            item->setToolTip(tr("Default preset"));
        }
        for (const sculpt::BrushPreset& preset : m_presets->user().presets) {
            const QString name = QString::fromStdString(preset.name);
            auto* item = new QListWidgetItem(tr("%1 (yours)").arg(name), m_list);
            item->setData(kNameRole, name);
            item->setToolTip(tr("Your preset, for the %1 brush").arg(QString::fromStdString(preset.brush)));
        }
        int row = 0;
        for (int i = 0; i < m_list->count(); ++i) {
            row = m_list->item(i)->data(kNameRole).toString() == current ? i : row;
        }
        m_list->setCurrentRow(row);
    }
    updateButtons();
}

QString PresetDock::currentName() const {
    const QListWidgetItem* item = m_list->currentItem();
    return item != nullptr ? item->data(kNameRole).toString() : QString();
}

void PresetDock::updateButtons() {
    const QString name = currentName();
    m_load->setEnabled(!name.isEmpty());
    m_export->setEnabled(!name.isEmpty());
    m_delete->setEnabled(m_presets->isUser(name));
}

bool PresetDock::loadCurrent() {
    const sculpt::BrushPreset* preset = m_presets->find(currentName());
    if (preset == nullptr || !m_strokes->applyPreset(*preset)) {
        return false;
    }
    emit message(tr("Loaded the brush preset “%1”").arg(currentName()));
    return true;
}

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
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(kNameRole).toString() == *given) {
            m_list->setCurrentRow(i);
        }
    }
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
