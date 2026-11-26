#include "app/stencil_dock.h"

#include "app/alpha_list.h"
#include "app/alpha_shelf.h"
#include "app/scroll_focus.h"
#include "app/stencil_controller.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace cumadh::app {

StencilDock::StencilDock(StencilController* stencil, AlphaShelf* stencils, QAction* showAction,
                         QAction* transformAction, QWidget* parent)
    : QDockWidget(tr("Stencils"), parent), m_stencil(stencil), m_stencils(stencils),
      m_transformAction(transformAction) {
    setObjectName(QStringLiteral("dock.stencils"));
    auto* contents = new QWidget(this);

    m_list = makeAlphaList(contents, tr("Stencils"));
    m_add = new QPushButton(tr("Add Images…"), contents);
    m_add->setToolTip(tr("Copy PNG or TIFF images into your stencil folder and list them here"));
    m_show = new QCheckBox(tr("Show stencil"), contents);
    m_show->setToolTip(tr("A hidden stencil is not drawn and does not affect the brushes"));
    m_opacitySlider = new QSlider(Qt::Horizontal, contents);
    m_opacitySlider->setRange(0, 100);
    m_opacitySlider->setFocusPolicy(Qt::StrongFocus);
    m_opacitySlider->setAccessibleName(tr("Stencil opacity"));
    m_opacityBox = new QSpinBox(contents);
    m_opacityBox->setRange(0, 100);
    m_opacityBox->setSuffix(tr(" %"));
    m_opacityBox->setAccessibleName(tr("Stencil opacity"));
    m_invert = new QCheckBox(tr("Invert stencil"), contents);
    m_tile = new QCheckBox(tr("Tile stencil"), contents);
    m_tile->setToolTip(tr("Repeat the stencil across the whole viewport"));
    // The placement as numbers (WCAG 2.5.7: what the S+drags do, without dragging).
    const auto placementBox = [contents](const QString& name, double minimum, double maximum, int decimals,
                                         double step, const QString& suffix) {
        auto* box = new QDoubleSpinBox(contents);
        box->setRange(minimum, maximum);
        box->setDecimals(decimals);
        box->setSingleStep(step);
        box->setSuffix(suffix);
        box->setAccessibleName(name);
        box->setKeyboardTracking(false); // typed digits apply on Enter or leaving the box
        return box;
    };
    constexpr double kFarthest = 100'000.0; // pixels: the stencil may lie off screen
    m_x = placementBox(tr("Stencil position X"), -kFarthest, kFarthest, 0, 10.0, tr(" px"));
    m_y = placementBox(tr("Stencil position Y"), -kFarthest, kFarthest, 0, 10.0, tr(" px"));
    m_angle = placementBox(tr("Stencil angle"), -180.0, 180.0, 1, 5.0, tr("°"));
    m_angle->setWrapping(true); // turning past 180° comes round to -180°
    m_scale = placementBox(tr("Stencil scale"), sculpt::StencilPlacement::kMinScale * 100.0,
                           sculpt::StencilPlacement::kMaxScale * 100.0, 1, 5.0, tr(" %"));
    m_x->setToolTip(tr("Where the stencil's centre is, in pixels from the viewport's left edge"));
    m_y->setToolTip(tr("Where the stencil's centre is, in pixels from the viewport's top edge"));
    m_angle->setToolTip(tr("How far the stencil is turned, clockwise"));
    m_scale->setToolTip(tr("The stencil's size: 100 % shows one image pixel per screen pixel"));
    m_fit = new QPushButton(tr("Fit to View"), contents);
    m_fit->setToolTip(tr("Show the whole stencil, centred and unrotated"));
    m_hint = new QLabel(contents);
    m_hint->setWordWrap(true);
    makeKeyboardReadable(m_hint);

    auto* opacityRow = new QHBoxLayout;
    opacityRow->addWidget(m_opacitySlider, 1);
    opacityRow->addWidget(m_opacityBox);
    auto* opacityLabel = new QLabel(tr("Opacity:"), contents);
    opacityLabel->setBuddy(m_opacitySlider);
    auto* form = new QFormLayout;
    form->addRow(m_show);
    form->addRow(opacityLabel, opacityRow);
    form->addRow(m_invert);
    form->addRow(m_tile);
    // No mnemonics: every letter of these labels is one elsewhere in the window (Tab reaches them).
    form->addRow(tr("Position X:"), m_x);
    form->addRow(tr("Position Y:"), m_y);
    form->addRow(tr("Angle:"), m_angle);
    form->addRow(tr("Scale:"), m_scale);
    form->addRow(m_fit);

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_add);
    layout->addLayout(form);
    layout->addWidget(m_hint);
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus);
    setWidget(scroll);
    keepFocusInView(scroll);

    connect(m_list, &QListWidget::currentRowChanged, this,
            [this](int row) { m_stencil->choose(alphaNameAt(m_list, row)); });
    connect(m_add, &QPushButton::clicked, this, &StencilDock::addImages);
    // The check box and the Show Stencil command (Q) are one setting.
    connect(m_show, &QCheckBox::toggled, showAction, &QAction::setChecked);
    connect(m_opacitySlider, &QSlider::valueChanged, this,
            [this](int value) { m_stencil->setOpacity(static_cast<float>(value) / 100.0f); });
    connect(m_opacityBox, &QSpinBox::valueChanged, this,
            [this](int value) { m_stencil->setOpacity(static_cast<float>(value) / 100.0f); });
    connect(m_invert, &QCheckBox::toggled, m_stencil, &StencilController::setInvert);
    connect(m_tile, &QCheckBox::toggled, m_stencil, &StencilController::setTile);
    connect(m_fit, &QPushButton::clicked, m_stencil, &StencilController::fitToView);
    // Each box changes its own field only: the others keep their unrounded values.
    connect(m_x, &QDoubleSpinBox::valueChanged, this, [this](double x) {
        sculpt::StencilPlacement placement = m_stencil->placement();
        placement.centre.x = static_cast<float>(x);
        m_stencil->setPlacement(placement);
    });
    connect(m_y, &QDoubleSpinBox::valueChanged, this, [this](double y) {
        sculpt::StencilPlacement placement = m_stencil->placement();
        placement.centre.y = static_cast<float>(y);
        m_stencil->setPlacement(placement);
    });
    connect(m_angle, &QDoubleSpinBox::valueChanged, this, [this](double degrees) {
        sculpt::StencilPlacement placement = m_stencil->placement();
        placement.angle = static_cast<float>(degrees);
        m_stencil->setPlacement(placement);
    });
    connect(m_scale, &QDoubleSpinBox::valueChanged, this, [this](double percent) {
        sculpt::StencilPlacement placement = m_stencil->placement();
        placement.scale = static_cast<float>(percent / 100.0);
        m_stencil->setPlacement(placement);
    });
    connect(m_stencil, &StencilController::changed, this, &StencilDock::sync);
    connect(m_stencils, &AlphaShelf::changed, this, &StencilDock::fillList);
    connect(m_transformAction, &QAction::changed, this, &StencilDock::updateHint); // remapped key
    fillList();
    updateHint();
    keepKeysForWidgets(contents);
}

void StencilDock::fillList() {
    fillAlphaList(m_list, *m_stencils, tr("None (no stencil)"));
    sync();
}

void StencilDock::sync() {
    const QSignalBlocker a(m_list);
    const QSignalBlocker b(m_show);
    const QSignalBlocker c(m_opacitySlider);
    const QSignalBlocker d(m_opacityBox);
    const QSignalBlocker e(m_invert);
    const QSignalBlocker f(m_tile);
    const QSignalBlocker g(m_x);
    const QSignalBlocker h(m_y);
    const QSignalBlocker i(m_angle);
    const QSignalBlocker j(m_scale);
    selectAlphaRow(m_list, m_stencil->name());
    const sculpt::StencilOptions& options = m_stencil->options();
    const int opacity = static_cast<int>(std::lround(options.opacity * 100.0f));
    m_show->setChecked(m_stencil->visible());
    m_opacitySlider->setValue(opacity);
    m_opacityBox->setValue(opacity);
    m_invert->setChecked(options.invert);
    m_tile->setChecked(options.tile);
    m_fit->setEnabled(m_stencil->hasStencil());
    const sculpt::StencilPlacement& placement = m_stencil->placement();
    m_x->setValue(placement.centre.x);
    m_y->setValue(placement.centre.y);
    m_angle->setValue(placement.angle);
    m_scale->setValue(placement.scale * 100.0);
    for (QDoubleSpinBox* box : {m_x, m_y, m_angle, m_scale}) {
        box->setEnabled(m_stencil->hasStencil());
    }
}

void StencilDock::updateHint() {
    const QString key = m_transformAction->shortcut().toString(QKeySequence::NativeText);
    m_hint->setText(
        key.isEmpty() ? tr("To move, turn or scale the stencil, give Transform Stencil a key in Preferences, "
                           "hold it and drag in the viewport.")
                      : tr("Hold %1 and drag in the viewport: the left button moves the stencil, the middle "
                           "button turns it, the right button scales it.")
                            .arg(key));
}

void StencilDock::addImages() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Stencil Images"), QString(),
                                                            tr("Images (*.png *.tif *.tiff *.exr)"));
    if (files.isEmpty()) {
        return;
    }
    QString error;
    m_stencils->addUserImages(files, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Add Stencil Images"), error);
    }
}

} // namespace cumadh::app
