#include "app/paint_layers_dock.h"

#include "app/hotkeys.h"
#include "app/item_delegate.h"
#include "app/level_controller.h"
#include "app/paint_controller.h"
#include "app/scroll_focus.h"
#include "app/widget_keys.h"
#include "paint/blend_mode.h"
#include "paint/channel_stack.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace cumadh::app {
namespace {

constexpr int kIdRole = Qt::UserRole;

QString blendName(paint::BlendMode mode) {
    switch (mode) {
    case paint::BlendMode::Normal: return PaintLayersDock::tr("Normal");
    case paint::BlendMode::Multiply: return PaintLayersDock::tr("Multiply");
    case paint::BlendMode::Screen: return PaintLayersDock::tr("Screen");
    case paint::BlendMode::Overlay: return PaintLayersDock::tr("Overlay");
    case paint::BlendMode::Add: return PaintLayersDock::tr("Add");
    case paint::BlendMode::Subtract: return PaintLayersDock::tr("Subtract");
    case paint::BlendMode::Darken: return PaintLayersDock::tr("Darken");
    case paint::BlendMode::Lighten: return PaintLayersDock::tr("Lighten");
    case paint::BlendMode::HardLight: return PaintLayersDock::tr("Hard Light");
    case paint::BlendMode::SoftLight: return PaintLayersDock::tr("Soft Light");
    case paint::BlendMode::Difference: return PaintLayersDock::tr("Difference");
    }
    return {};
}

} // namespace

PaintLayersDock::PaintLayersDock(PaintController* paint, LevelController* levels, QMenu* paintMenu,
                                 HotkeyManager* hotkeys, QAction* setUpChannel, QWidget* parent)
    : QDockWidget(tr("Paint Layers"), parent), m_paint(paint), m_levels(levels), m_setUp(setUpChannel) {
    setObjectName(QStringLiteral("dock.paintLayers"));

    m_new = addCommand(paintMenu, hotkeys, "paintLayer.new", tr("&New Paint Layer"),
                       tr("Add an empty paint layer on top of the channel's layers"));
    m_duplicate = addCommand(paintMenu, hotkeys, "paintLayer.duplicate", tr("Dup&licate Paint Layer"),
                             tr("Copy the current paint layer above itself"));
    m_delete = addCommand(paintMenu, hotkeys, "paintLayer.delete", tr("Dele&te Paint Layer"),
                          tr("Delete the current paint layer"));
    m_mergeDown = addCommand(paintMenu, hotkeys, "paintLayer.mergeDown", tr("Mer&ge Paint Layer Down"),
                             tr("Merge the current paint layer into the one below it"));
    m_moveUp = addCommand(paintMenu, hotkeys, "paintLayer.moveUp", tr("Move Paint Layer &Up"),
                          tr("Move the current paint layer one place up"));
    m_moveDown = addCommand(paintMenu, hotkeys, "paintLayer.moveDown", tr("Move Paint Layer Do&wn"),
                            tr("Move the current paint layer one place down"));
    m_rename = addCommand(paintMenu, hotkeys, "paintLayer.rename", tr("&Rename Paint Layer…"),
                          tr("Give the current paint layer a new name"));
    connect(m_new, &QAction::triggered, m_paint, &PaintController::newLayer);
    connect(m_duplicate, &QAction::triggered, m_paint, &PaintController::duplicateLayer);
    connect(m_delete, &QAction::triggered, m_paint, &PaintController::deleteLayer);
    connect(m_mergeDown, &QAction::triggered, m_paint, &PaintController::mergeDown);
    connect(m_moveUp, &QAction::triggered, m_paint, &PaintController::moveUp);
    connect(m_moveDown, &QAction::triggered, m_paint, &PaintController::moveDown);
    connect(m_rename, &QAction::triggered, this, &PaintLayersDock::renameCurrent);

    auto* contents = new QWidget(this);
    m_heading = new QLabel(contents);
    m_heading->setWordWrap(true);
    m_heading->setAccessibleName(tr("Painted channel"));
    makeKeyboardReadable(m_heading);
    auto* listLabel = new QLabel(tr("Paint layers, top first:"), contents);
    m_list = new QListWidget(contents);
    m_list->setObjectName(QStringLiteral("paintLayers.list"));
    m_list->setAccessibleName(tr("Paint layers"));
    m_list->setAccessibleDescription(tr("The current layer receives paint strokes. Space shows or hides it"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setMinimumHeight(80);
    installItemDelegate(m_list);
    listLabel->setBuddy(m_list);
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (!m_syncing && item->data(kIdRole).toUInt() != 0) {
            m_paint->setVisible(item->data(kIdRole).toUInt(), item->checkState() == Qt::Checked);
        }
    });
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        const uint32_t id = row >= 0 ? m_list->item(row)->data(kIdRole).toUInt() : 0;
        if (!m_syncing && id != 0) {
            m_paint->setCurrentLayer(id);
        }
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { renameCurrent(); });

    auto* controls = new QWidget(contents);
    m_visible = new QCheckBox(tr("Visible"), controls);
    m_visible->setObjectName(QStringLiteral("paintLayers.visible"));
    m_locked = new QCheckBox(tr("Locked"), controls);
    m_locked->setObjectName(QStringLiteral("paintLayers.locked"));
    connect(m_visible, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_paint->setVisible(m_paint->currentLayer(), on);
        }
    });
    connect(m_locked, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_paint->setLocked(m_paint->currentLayer(), on);
        }
    });
    auto* opacityLabel = new QLabel(tr("Opacity:"), controls);
    m_opacitySlider = new QSlider(Qt::Horizontal, controls);
    m_opacitySlider->setObjectName(QStringLiteral("paintLayers.opacitySlider"));
    m_opacitySlider->setAccessibleName(tr("Paint layer opacity"));
    m_opacitySlider->setRange(0, 100);
    m_opacitySlider->setPageStep(10);
    m_opacitySlider->setTracking(false);
    m_opacitySlider->setFocusPolicy(Qt::StrongFocus);
    m_opacitySpin = new QSpinBox(controls);
    m_opacitySpin->setObjectName(QStringLiteral("paintLayers.opacitySpin"));
    m_opacitySpin->setAccessibleName(tr("Paint layer opacity"));
    m_opacitySpin->setRange(0, 100);
    m_opacitySpin->setSuffix(tr(" %"));
    m_opacitySpin->setKeyboardTracking(false);
    opacityLabel->setBuddy(m_opacitySpin);
    connect(m_opacitySlider, &QSlider::sliderMoved, this, [this](int value) {
        const QSignalBlocker blocker(m_opacitySpin);
        m_opacitySpin->setValue(value);
    });
    const auto applyOpacity = [this](int value) {
        if (m_syncing) {
            return;
        }
        m_syncing = true;
        m_opacitySlider->setValue(value);
        m_opacitySpin->setValue(value);
        m_syncing = false;
        m_paint->setOpacity(m_paint->currentLayer(), value);
    };
    connect(m_opacitySlider, &QSlider::valueChanged, this, applyOpacity);
    connect(m_opacitySpin, &QSpinBox::valueChanged, this, applyOpacity);
    auto* blendLabel = new QLabel(tr("Blend mode:"), controls);
    m_blend = new QComboBox(controls);
    m_blend->setObjectName(QStringLiteral("paintLayers.blend"));
    m_blend->setAccessibleName(tr("Paint layer blend mode"));
    for (const paint::BlendMode mode : paint::allBlendModes()) {
        m_blend->addItem(blendName(mode), static_cast<int>(mode));
    }
    blendLabel->setBuddy(m_blend);
    connect(m_blend, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_syncing) {
            m_paint->setBlendMode(m_paint->currentLayer(),
                                  static_cast<paint::BlendMode>(m_blend->currentData().toInt()));
        }
    });

    const auto button = [controls](QAction* action, const QString& text, const char* name) {
        auto* pushButton = new QPushButton(text, controls);
        pushButton->setObjectName(QLatin1String(name));
        pushButton->setToolTip(action->statusTip());
        QObject::connect(pushButton, &QPushButton::clicked, action, &QAction::trigger);
        QObject::connect(action, &QAction::enabledChanged, pushButton, &QPushButton::setEnabled);
        pushButton->setEnabled(action->isEnabled());
        return pushButton;
    };
    auto* grid = new QGridLayout(controls);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->addWidget(m_visible, 0, 0);
    grid->addWidget(m_locked, 0, 1);
    auto* opacityRow = new QHBoxLayout;
    opacityRow->addWidget(opacityLabel);
    opacityRow->addWidget(m_opacitySlider, 1);
    opacityRow->addWidget(m_opacitySpin);
    grid->addLayout(opacityRow, 1, 0, 1, 2);
    auto* blendRow = new QHBoxLayout;
    blendRow->addWidget(blendLabel);
    blendRow->addWidget(m_blend, 1);
    grid->addLayout(blendRow, 2, 0, 1, 2);
    grid->addWidget(button(m_setUp, tr("Set Up Channel…"), "paintLayers.setUp"), 3, 0, 1, 2);
    grid->addWidget(button(m_new, tr("New"), "paintLayers.new"), 4, 0);
    grid->addWidget(button(m_duplicate, tr("Duplicate"), "paintLayers.duplicate"), 4, 1);
    grid->addWidget(button(m_moveUp, tr("Move Up"), "paintLayers.moveUp"), 5, 0);
    grid->addWidget(button(m_moveDown, tr("Move Down"), "paintLayers.moveDown"), 5, 1);
    grid->addWidget(button(m_mergeDown, tr("Merge Down"), "paintLayers.mergeDown"), 6, 0);
    grid->addWidget(button(m_delete, tr("Delete"), "paintLayers.delete"), 6, 1);
    grid->addWidget(button(m_rename, tr("Rename…"), "paintLayers.rename"), 7, 0);
    keepKeysForWidgets(controls);

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_heading);
    layout->addWidget(listLabel);
    layout->addWidget(m_list, 1);
    layout->addWidget(controls);
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    setWidget(scroll);
    keepFocusInView(scroll);
    keepKeysForWidgets(m_list); // Space toggles the current layer's visibility

    connect(m_paint, &PaintController::layersChanged, this, &PaintLayersDock::rebuild);
    connect(m_paint, &PaintController::currentLayerChanged, this, [this] {
        if (!m_levels->busy()) {
            updateControls();
        }
    });
    connect(m_levels, &LevelController::busyChanged, this, [this](bool busy) {
        if (busy) {
            for (QAction* action :
                 {m_new, m_duplicate, m_delete, m_mergeDown, m_moveUp, m_moveDown, m_rename}) {
                action->setEnabled(false);
            }
            for (QWidget* control : {static_cast<QWidget*>(m_visible), static_cast<QWidget*>(m_locked),
                                     static_cast<QWidget*>(m_opacitySlider),
                                     static_cast<QWidget*>(m_opacitySpin), static_cast<QWidget*>(m_blend)}) {
                control->setEnabled(false);
            }
        }
    });
    rebuild();
}

QAction* PaintLayersDock::addCommand(QMenu* menu, HotkeyManager* hotkeys, const char* id, const QString& text,
                                     const QString& tip) {
    QAction* action = menu->addAction(text);
    action->setObjectName(QLatin1String(id));
    action->setStatusTip(tip);
    addAction(action);
    hotkeys->registerAction(action, QString());
    return action;
}

void PaintLayersDock::rebuild() {
    if (m_levels->busy()) {
        return; // a command may be changing the stack; rebuilt when it is done
    }
    m_syncing = true;
    m_list->clear();
    const paint::ChannelStack* stack = m_paint->stack();
    const QString channel = paintChannelTitle(m_paint->channel());
    if (m_paint->objectName().isEmpty()) {
        m_heading->setText(tr("No object"));
    } else if (stack == nullptr) {
        //: %1 object, %2 channel
        m_heading->setText(
            tr("%1, %2: not set up. Use Set Up Channel to paint it.").arg(m_paint->objectName(), channel));
    } else {
        m_heading->setText(tr("%1, %2 (%3 x %3)").arg(m_paint->objectName(), channel).arg(stack->side()));
    }
    const uint32_t current = m_paint->currentLayer();
    int currentRow = -1;
    if (stack != nullptr) {
        for (auto layer = stack->layers().rbegin(); layer != stack->layers().rend(); ++layer) {
            QStringList notes;
            const int percent = static_cast<int>(std::lround(layer->opacity * 100.0f));
            if (percent != 100) {
                notes << tr("%1 %").arg(percent);
            }
            if (layer->blend != paint::BlendMode::Normal) {
                notes << blendName(layer->blend);
            }
            if (layer->locked) {
                notes << tr("locked");
            }
            QString text = QString::fromStdString(layer->name);
            if (!notes.isEmpty()) {
                text += QStringLiteral(" (") + notes.join(QStringLiteral(", ")) + QLatin1Char(')');
            }
            auto* item = new QListWidgetItem(text, m_list);
            item->setData(kIdRole, layer->id);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setCheckState(layer->visible ? Qt::Checked : Qt::Unchecked);
            if (layer->id == current) {
                currentRow = m_list->count() - 1;
            }
        }
    }
    if (m_list->count() == 0) {
        // Say why the list is empty in it, too: a screen reader in the list hears it.
        auto* note = new QListWidgetItem(
            stack == nullptr ? tr("No layers: the channel is not set up") : tr("No layers"), m_list);
        note->setData(kIdRole, 0u);
        note->setFlags(Qt::ItemIsEnabled);
        currentRow = 0;
    }
    m_list->setCurrentRow(currentRow);
    updateControls();
    m_syncing = false;
}

void PaintLayersDock::updateControls() {
    const paint::ChannelStack* stack = m_paint->stack();
    const paint::PaintLayer* layer = stack != nullptr ? stack->layer(m_paint->currentLayer()) : nullptr;
    const bool onLayer = layer != nullptr;
    const bool idle = !m_levels->busy();
    m_setUp->setEnabled(stack == nullptr && !m_paint->objectName().isEmpty());
    m_new->setEnabled(stack != nullptr && idle);
    for (QAction* action : {m_duplicate, m_delete, m_rename}) {
        action->setEnabled(onLayer && idle);
    }
    const std::size_t index = onLayer ? *stack->indexOf(layer->id) : 0;
    m_mergeDown->setEnabled(onLayer && idle && index > 0);
    m_moveUp->setEnabled(onLayer && idle && index + 1 < stack->layers().size());
    m_moveDown->setEnabled(onLayer && idle && index > 0);
    for (QWidget* control : {static_cast<QWidget*>(m_visible), static_cast<QWidget*>(m_locked),
                             static_cast<QWidget*>(m_opacitySlider), static_cast<QWidget*>(m_opacitySpin),
                             static_cast<QWidget*>(m_blend)}) {
        control->setEnabled(onLayer && idle);
    }
    const bool wasSyncing = m_syncing;
    m_syncing = true;
    m_visible->setChecked(onLayer && layer->visible);
    m_locked->setChecked(onLayer && layer->locked);
    const int percent = onLayer ? static_cast<int>(std::lround(layer->opacity * 100.0f)) : 100;
    m_opacitySlider->setValue(percent);
    m_opacitySpin->setValue(percent);
    m_blend->setCurrentIndex(
        m_blend->findData(static_cast<int>(onLayer ? layer->blend : paint::BlendMode::Normal)));
    m_syncing = wasSyncing;
}

void PaintLayersDock::renameCurrent() {
    const paint::ChannelStack* stack = m_paint->stack();
    const paint::PaintLayer* layer = stack != nullptr ? stack->layer(m_paint->currentLayer()) : nullptr;
    if (layer == nullptr) {
        return;
    }
    const uint32_t id = layer->id;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename Paint Layer"), tr("Layer name:"),
                                               QLineEdit::Normal, QString::fromStdString(layer->name), &ok);
    if (ok) {
        m_paint->rename(id, name);
    }
}

} // namespace cumadh::app
