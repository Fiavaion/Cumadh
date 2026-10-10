#include "app/layers_dock.h"

#include "app/hotkeys.h"
#include "app/item_delegate.h"
#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/scroll_focus.h"
#include "app/widget_keys.h"
#include "core/multires/sculpt_layers.h"

#include <QAction>
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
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

#include <algorithm>
#include <cmath>

namespace cre::app {
namespace {

constexpr int kIdRole = Qt::UserRole;
constexpr int kMinimumRows = 4; // the list's least height, in rows

// Keeps unmodified keys with the focused list (Space toggles the current layer's
// visibility, arrows move) instead of the viewport's single-key hotkeys, like
// keepKeysForWidgets, except the keys bound to the panel's own commands (Delete deletes
// the current layer), which must still reach their actions.
class ListKeys final : public QObject {
  public:
    ListKeys(QWidget* dock, QObject* parent) : QObject(parent), m_dock(dock) {}

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::ShortcutOverride) {
            const auto* key = static_cast<QKeyEvent*>(event);
            const Qt::KeyboardModifiers commandModifiers =
                Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
            if (key->modifiers() & commandModifiers) {
                return QObject::eventFilter(watched, event);
            }
            const QKeySequence pressed(key->keyCombination());
            for (const QAction* action : m_dock->actions()) {
                if (action->isEnabled() && action->shortcuts().contains(pressed)) {
                    return QObject::eventFilter(watched, event); // the command's shortcut fires
                }
            }
            event->accept();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

  private:
    QWidget* m_dock;
};

} // namespace

LayersDock::LayersDock(LayerController* layers, LevelController* levels, QMenu* layersMenu,
                       HotkeyManager* hotkeys, QWidget* parent)
    : QDockWidget(tr("Layers"), parent), m_layers(layers), m_levels(levels) {
    setObjectName(QStringLiteral("dock.layers"));

    // ---- Commands: the menu, the hotkey table and the buttons share them ----
    m_new = addCommand(layersMenu, hotkeys, "layer.new", tr("&New Layer"), QString(),
                       tr("Add an empty sculpt layer on top of the shown level's layers"));
    m_duplicate = addCommand(layersMenu, hotkeys, "layer.duplicate", tr("&Duplicate Layer"), QString(),
                             tr("Copy the current sculpt layer above itself"));
    // §8: Delete deletes the current layer while the Layers panel has focus.
    m_delete = addCommand(layersMenu, hotkeys, "layer.delete", tr("D&elete Layer"), QStringLiteral("Delete"),
                          tr("Delete the current sculpt layer"));
    m_delete->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_mergeDown =
        addCommand(layersMenu, hotkeys, "layer.mergeDown", tr("&Merge Layer Down"), QString(),
                   tr("Merge the current sculpt layer into the one below it, or into the base detail"));
    m_moveUp = addCommand(layersMenu, hotkeys, "layer.moveUp", tr("Move Layer &Up"), QString(),
                          tr("Move the current sculpt layer one place up"));
    m_moveDown = addCommand(layersMenu, hotkeys, "layer.moveDown", tr("Move Layer Do&wn"), QString(),
                            tr("Move the current sculpt layer one place down"));
    m_rename = addCommand(layersMenu, hotkeys, "layer.rename", tr("&Rename Layer…"), QString(),
                          tr("Give the current sculpt layer a new name"));
    layersMenu->addSeparator();
    m_toggleVisible = addCommand(layersMenu, hotkeys, "layer.toggleVisible", tr("&Show or Hide Layer"),
                                 QString(), tr("Show or hide (mute) the current sculpt layer"));
    m_toggleLocked =
        addCommand(layersMenu, hotkeys, "layer.toggleLocked", tr("&Lock or Unlock Layer"), QString(),
                   tr("Lock the current sculpt layer against sculpting, or unlock it"));
    connect(m_new, &QAction::triggered, m_layers, &LayerController::newLayer);
    connect(m_duplicate, &QAction::triggered, m_layers, &LayerController::duplicateLayer);
    connect(m_delete, &QAction::triggered, m_layers, &LayerController::deleteLayer);
    connect(m_mergeDown, &QAction::triggered, m_layers, &LayerController::mergeDown);
    connect(m_moveUp, &QAction::triggered, m_layers, &LayerController::moveUp);
    connect(m_moveDown, &QAction::triggered, m_layers, &LayerController::moveDown);
    connect(m_rename, &QAction::triggered, this, &LayersDock::renameCurrent);
    connect(m_toggleVisible, &QAction::triggered, m_layers, &LayerController::toggleVisible);
    connect(m_toggleLocked, &QAction::triggered, m_layers, &LayerController::toggleLocked);

    // ---- The list ----
    auto* contents = new QWidget(this);
    m_heading = new QLabel(contents);
    m_heading->setWordWrap(true);
    auto* listLabel = new QLabel(tr("Sculpt layers, top first:"), contents);
    m_listLabel = listLabel;
    m_list = new QListWidget(contents);
    m_list->setObjectName(QStringLiteral("layers.list"));
    m_list->setAccessibleName(tr("Sculpt layers"));
    m_list->setAccessibleDescription(
        tr("The current layer receives strokes. Space shows or hides it; Delete deletes it"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setMinimumHeight(80);
    installItemDelegate(m_list); // a visible selection and focus frame (item_delegate.h)
    listLabel->setBuddy(m_list);
    m_list->installEventFilter(new ListKeys(this, m_list));
    connect(m_list, &QListWidget::itemChanged, this, &LayersDock::onItemChanged);
    connect(m_list, &QListWidget::currentRowChanged, this, &LayersDock::onCurrentRowChanged);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        if (item->data(kIdRole).toUInt() != kBaseDetail) {
            renameCurrent();
        }
    });

    // ---- The current layer's properties ----
    auto* controls = new QWidget(contents);
    m_target = new QLabel(controls);
    m_target->setObjectName(QStringLiteral("layers.target"));
    m_target->setAccessibleName(tr("Where strokes go"));
    m_target->setWordWrap(true);
    makeKeyboardReadable(m_target);
    m_visible = new QCheckBox(tr("Visible"), controls);
    m_visible->setObjectName(QStringLiteral("layers.visible"));
    m_locked = new QCheckBox(tr("Locked"), controls);
    m_locked->setObjectName(QStringLiteral("layers.locked"));
    connect(m_visible, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_layers->setVisible(m_layers->currentLayer(), on);
        }
    });
    connect(m_locked, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_layers->setLocked(m_layers->currentLayer(), on);
        }
    });

    auto* opacityLabel = new QLabel(tr("Opacity:"), controls);
    m_opacitySlider = new QSlider(Qt::Horizontal, controls);
    m_opacitySlider->setObjectName(QStringLiteral("layers.opacitySlider"));
    m_opacitySlider->setAccessibleName(tr("Layer opacity"));
    m_opacitySlider->setRange(-100, 100); // §7: negative inverts the layer
    m_opacitySlider->setPageStep(10);
    m_opacitySlider->setTracking(false); // one command when released, not one per pixel
    m_opacitySpin = new QSpinBox(controls);
    m_opacitySpin->setObjectName(QStringLiteral("layers.opacitySpin"));
    m_opacitySpin->setAccessibleName(tr("Layer opacity"));
    m_opacitySpin->setRange(-100, 100);
    m_opacitySpin->setSuffix(tr(" %"));
    m_opacitySpin->setKeyboardTracking(false); // applied on Enter, arrows or leaving the box
    opacityLabel->setBuddy(m_opacitySpin);
    connect(m_opacitySlider, &QSlider::sliderMoved, this, [this](int value) {
        const QSignalBlocker blocker(m_opacitySpin); // shows the value while dragging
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
        m_layers->setOpacity(m_layers->currentLayer(), value);
    };
    connect(m_opacitySlider, &QSlider::valueChanged, this, applyOpacity);
    connect(m_opacitySpin, &QSpinBox::valueChanged, this, applyOpacity);

    const auto button = [this, controls](QAction* action, const QString& text, const char* name) {
        auto* pushButton = new QPushButton(text, controls);
        pushButton->setObjectName(QLatin1String(name));
        pushButton->setToolTip(action->statusTip());
        connect(pushButton, &QPushButton::clicked, action, &QAction::trigger);
        connect(action, &QAction::enabledChanged, pushButton, &QPushButton::setEnabled);
        return pushButton;
    };
    auto* grid = new QGridLayout(controls);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->addWidget(m_target, 0, 0, 1, 2);
    grid->addWidget(m_visible, 1, 0);
    grid->addWidget(m_locked, 1, 1);
    auto* opacityRow = new QHBoxLayout;
    opacityRow->addWidget(opacityLabel);
    opacityRow->addWidget(m_opacitySlider, 1);
    opacityRow->addWidget(m_opacitySpin);
    grid->addLayout(opacityRow, 2, 0, 1, 2);
    grid->addWidget(button(m_new, tr("New"), "layers.new"), 3, 0);
    grid->addWidget(button(m_duplicate, tr("Duplicate"), "layers.duplicate"), 3, 1);
    grid->addWidget(button(m_moveUp, tr("Move Up"), "layers.moveUp"), 4, 0);
    grid->addWidget(button(m_moveDown, tr("Move Down"), "layers.moveDown"), 4, 1);
    grid->addWidget(button(m_mergeDown, tr("Merge Down"), "layers.mergeDown"), 5, 0);
    grid->addWidget(button(m_delete, tr("Delete"), "layers.delete"), 5, 1);
    grid->addWidget(button(m_rename, tr("Rename…"), "layers.rename"), 6, 0);
    keepKeysForWidgets(controls); // Space presses the focused button, not orthographic view

    // The list keeps room for its rows; the controls below it scroll on their own (see the
    // header). The whole panel still scrolls when it is shorter than even that.
    m_contents = contents;
    m_controls = controls;
    m_controlsScroll = new QScrollArea(contents);
    m_controlsScroll->setObjectName(QStringLiteral("layers.controlsScroll"));
    m_controlsScroll->setWidget(controls);
    m_controlsScroll->setWidgetResizable(true);
    m_controlsScroll->setFrameShape(QFrame::NoFrame);
    m_controlsScroll->setFocusPolicy(Qt::NoFocus); // a frame, not a stop: Tab goes to the controls
    m_controlsScroll->setMinimumHeight(0);
    keepFocusInView(m_controlsScroll); // the focused control in view
    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_heading);
    layout->addWidget(listLabel);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_controlsScroll);
    contents->installEventFilter(this); // balanceHeights on each resize
    // Not widgetResizable: that sizes contents with a word-wrapped label (the heading) to
    // their preferred height, taller than the panel, so the whole panel scrolled again.
    // eventFilter gives them the panel's size instead, or their least height if more.
    m_panelScroll = new QScrollArea(this);
    m_panelScroll->setObjectName(QStringLiteral("layers.panelScroll"));
    m_panelScroll->setWidget(contents);
    m_panelScroll->setFrameShape(QFrame::NoFrame);
    m_panelScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_panelScroll->setFocusPolicy(Qt::NoFocus); // Tab goes to the list and the controls
    m_panelScroll->viewport()->installEventFilter(this);
    setWidget(m_panelScroll);
    keepFocusInView(m_panelScroll); // a panel too short even for the list and a row of controls

    connect(m_layers, &LayerController::layersChanged, this, &LayersDock::rebuild);
    // While a job runs the stack may be changing: every command and control waits (the
    // controller refuses them too). When it ends, layersChanged rebuilds and re-enables.
    connect(m_levels, &LevelController::busyChanged, this, [this](bool busy) {
        if (!busy) {
            return;
        }
        for (QAction* action : {m_new, m_duplicate, m_delete, m_mergeDown, m_moveUp, m_moveDown, m_rename,
                                m_toggleVisible, m_toggleLocked}) {
            action->setEnabled(false);
        }
        for (QWidget* control :
             {static_cast<QWidget*>(m_visible), static_cast<QWidget*>(m_locked),
              static_cast<QWidget*>(m_opacitySlider), static_cast<QWidget*>(m_opacitySpin)}) {
            control->setEnabled(false);
        }
    });
    connect(m_layers, &LayerController::currentLayerChanged, this, [this] {
        if (!m_levels->busy()) {
            selectCurrentRow(); // also when another command chose it (an imported layer)
            updateControls();
        }
    });
    rebuild();
}

QAction* LayersDock::addCommand(QMenu* menu, HotkeyManager* hotkeys, const char* id, const QString& text,
                                const QString& shortcut, const QString& tip) {
    QAction* action = menu->addAction(text);
    action->setObjectName(QLatin1String(id));
    action->setStatusTip(tip);
    addAction(action); // a panel-wide shortcut (Delete) needs the action on the panel
    hotkeys->registerAction(action, shortcut);
    return action;
}

uint32_t LayersDock::idOfRow(int row) const {
    const QListWidgetItem* item = m_list->item(row);
    return item != nullptr ? item->data(kIdRole).toUInt() : kBaseDetail;
}

void LayersDock::rebuild() {
    if (m_levels->busy()) {
        return; // a layer command may be changing the stack; rebuilt when it is done
    }
    m_syncing = true;
    m_list->clear();
    const LayerStack* stack = m_layers->layers();
    const std::size_t level = m_layers->level();
    if (stack == nullptr) {
        m_heading->setText(tr("No object"));
    } else if (level == 0) {
        m_heading->setText(tr("%1, level 0 (the base): sculpt layers need a subdivision level.")
                               .arg(m_layers->objectName()));
    } else {
        //: %1 object name, %2 subdivision level
        m_heading->setText(tr("%1, level %2").arg(m_layers->objectName()).arg(level));
    }
    const uint32_t current = m_layers->currentLayer();
    int currentRow = -1;
    if (stack != nullptr && level > 0) {
        for (auto layer = stack->layers.rbegin(); layer != stack->layers.rend(); ++layer) {
            QStringList notes;
            const int percent = static_cast<int>(std::lround(layer->opacity * 100.0f));
            if (percent != 100) {
                notes << tr("%1 %").arg(percent);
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
    if (stack != nullptr) {
        auto* base = new QListWidgetItem(tr("Base (no layer)"), m_list);
        base->setData(kIdRole, kBaseDetail);
        base->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        base->setToolTip(tr("Strokes go to the level itself when no layer is chosen"));
        if (currentRow < 0) {
            currentRow = m_list->count() - 1;
        }
    }
    m_list->setCurrentRow(currentRow);
    if (QListWidgetItem* item = m_list->currentItem()) {
        m_list->scrollToItem(item); // the current layer in view, also in a short list
    }
    balanceHeights(); // the rows' height is known once there is a row
    updateControls();
    m_syncing = false;
}

bool LayersDock::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize) {
        if (watched == m_contents) {
            balanceHeights();
        } else if (m_panelScroll != nullptr && watched == m_panelScroll->viewport()) {
            const QSize panel = m_panelScroll->viewport()->size();
            m_contents->resize(panel.width(),
                               std::max(panel.height(), m_contents->minimumSizeHint().height()));
        }
    }
    return QDockWidget::eventFilter(watched, event);
}

void LayersDock::balanceHeights() {
    if (m_contents == nullptr || m_contents->layout() == nullptr) {
        return;
    }
    const int row = m_list->count() > 0 ? m_list->sizeHintForRow(0) : 2 * fontMetrics().height();
    const int listWanted = kMinimumRows * row + 2 * m_list->frameWidth();
    // What the heading (wrapped to the width) and the list's label take above the list, and
    // the gaps between the four rows of the layout. (Called before the layout has placed
    // the widgets for the new size, so from size hints, not geometry.)
    const QMargins margins = m_contents->layout()->contentsMargins();
    const int width = m_contents->width() - margins.left() - margins.right();
    const int above = std::max(m_heading->heightForWidth(width), m_heading->sizeHint().height()) +
                      m_listLabel->sizeHint().height();
    const int room = m_contents->height() - margins.top() - margins.bottom() - above -
                     3 * m_contents->layout()->spacing() - listWanted;
    const int least = 2 * fontMetrics().height(); // a row of controls, so the focused one shows
    m_controlsScroll->setMinimumHeight(least);
    m_controlsScroll->setMaximumHeight(
        std::clamp(room, least, std::max(least, m_controls->sizeHint().height())));
}

void LayersDock::selectCurrentRow() {
    const uint32_t current = m_layers->currentLayer();
    for (int row = 0; row < m_list->count(); ++row) {
        if (idOfRow(row) == current) {
            if (row != m_list->currentRow()) {
                const bool wasSyncing = m_syncing;
                m_syncing = true;
                m_list->setCurrentRow(row);
                m_syncing = wasSyncing;
            }
            m_list->scrollToItem(m_list->item(row));
            return;
        }
    }
}

void LayersDock::updateControls() {
    const LayerStack* stack = m_layers->layers();
    const bool levelHasLayers = stack != nullptr && m_layers->level() > 0;
    const uint32_t current = m_layers->currentLayer();
    const SculptLayer* layer = levelHasLayers ? stack->find(current) : nullptr;
    const bool onLayer = layer != nullptr;
    m_new->setEnabled(levelHasLayers);
    for (QAction* action : {m_duplicate, m_delete, m_mergeDown, m_rename, m_toggleVisible, m_toggleLocked}) {
        action->setEnabled(onLayer);
    }
    const std::size_t index = onLayer ? *stack->indexOf(current) : 0;
    m_moveUp->setEnabled(onLayer && index + 1 < stack->layers.size());
    m_moveDown->setEnabled(onLayer && index > 0);
    m_visible->setEnabled(onLayer);
    m_locked->setEnabled(onLayer);
    m_opacitySlider->setEnabled(onLayer);
    m_opacitySpin->setEnabled(onLayer);
    const bool wasSyncing = m_syncing;
    m_syncing = true;
    m_visible->setChecked(onLayer && layer->visible);
    m_locked->setChecked(onLayer && layer->locked);
    const int percent = onLayer ? static_cast<int>(std::lround(layer->opacity * 100.0f)) : 100;
    m_opacitySlider->setValue(percent);
    m_opacitySpin->setValue(percent);
    m_syncing = wasSyncing;
    if (!levelHasLayers) {
        m_target->setText(tr("Strokes go to the mesh itself."));
    } else if (onLayer) {
        m_target->setText(tr("Strokes go to layer “%1”.").arg(QString::fromStdString(layer->name)));
    } else {
        m_target->setText(tr("Strokes go to the base detail (no layer)."));
    }
}

void LayersDock::onItemChanged(QListWidgetItem* item) {
    if (m_syncing) {
        return;
    }
    m_layers->setVisible(item->data(kIdRole).toUInt(), item->checkState() == Qt::Checked);
}

void LayersDock::onCurrentRowChanged(int row) {
    if (m_syncing || row < 0) {
        return;
    }
    m_layers->setCurrentLayer(idOfRow(row)); // updates the controls through currentLayerChanged
}

void LayersDock::renameCurrent() {
    const LayerStack* stack = m_layers->layers();
    const SculptLayer* layer = stack != nullptr ? stack->find(m_layers->currentLayer()) : nullptr;
    if (layer == nullptr) {
        return;
    }
    const uint32_t id = layer->id;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename Layer"), tr("Layer name:"), QLineEdit::Normal,
                                               QString::fromStdString(layer->name), &ok);
    if (ok) {
        m_layers->rename(id, name);
    }
}

} // namespace cre::app
