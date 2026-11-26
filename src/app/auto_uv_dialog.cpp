#include "app/auto_uv_dialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace cumadh::app {

AutoUvDialog::AutoUvDialog(const QString& objectName, const uv::UnwrapOptions& options,
                           const QString& controls, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Auto UV"));
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(
        tr("Unwrap %1 automatically. Its UVs are replaced; Edit > Undo puts them back.").arg(objectName),
        this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* form = new QFormLayout;
    m_size = new QComboBox(this);
    for (const int size : kSizes) {
        m_size->addItem(tr("%1 x %1").arg(size), size);
    }
    const auto* chosen = std::find(std::begin(kSizes), std::end(kSizes), options.resolution);
    m_size->setCurrentIndex(chosen == std::end(kSizes) ? 2 : static_cast<int>(chosen - std::begin(kSizes)));
    m_size->setAccessibleName(tr("Texture size"));
    m_size->setToolTip(tr("The texture size the margin is measured at, per UDIM tile"));

    m_margin = new QSpinBox(this);
    m_margin->setRange(0, 64);
    m_margin->setValue(options.margin);
    //: The unit of the UV margin: texels of the texture size chosen above
    m_margin->setSuffix(tr(" texels"));
    m_margin->setAccessibleName(tr("Margin"));
    m_margin->setToolTip(tr("Space kept free between charts, so painting and baking do not bleed across"));

    m_tiles = new QSpinBox(this);
    m_tiles->setRange(1, 100);
    m_tiles->setValue(options.tiles);
    m_tiles->setAccessibleName(tr("UDIM tiles"));
    m_tiles->setToolTip(
        tr("Spread the charts over this many UDIM tiles, from 1001 on: more tiles, more texels"));

    m_symmetry = new QComboBox(this);
    m_symmetry->addItem(tr("Off"));
    m_symmetry->addItem(tr("X (left and right)"));
    m_symmetry->addItem(tr("Y (top and bottom)"));
    m_symmetry->addItem(tr("Z (front and back)"));
    m_symmetry->setCurrentIndex(options.symmetryAxis ? *options.symmetryAxis + 1 : 0);
    m_symmetry->setAccessibleName(tr("Symmetry"));
    m_symmetry->setToolTip(tr("Unwrap one half and give the other half the mirror image of its layout"));

    m_strength = new QSpinBox(this);
    m_strength->setRange(0, 400);
    m_strength->setSingleStep(25);
    m_strength->setValue(static_cast<int>(std::lround(options.controlStrength * 100.0f)));
    m_strength->setSuffix(QStringLiteral(" %"));
    m_strength->setAccessibleName(tr("Protect and attract strength"));
    m_strength->setToolTip(
        tr("How strongly painted Protect keeps seams away and painted Attract draws them in"));

    form->addRow(tr("Texture &size:"), m_size);
    form->addRow(tr("&Margin:"), m_margin);
    form->addRow(tr("&UDIM tiles:"), m_tiles);
    form->addRow(tr("S&ymmetry:"), m_symmetry);
    form->addRow(tr("&Protect / attract strength:"), m_strength);
    layout->addLayout(form);

    auto* controlsLabel = new QLabel(controls, this);
    controlsLabel->setWordWrap(true);
    controlsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(controlsLabel);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Un&wrap")); // U is UDIM tiles'
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

uv::UnwrapOptions AutoUvDialog::options() const {
    uv::UnwrapOptions options;
    options.resolution = m_size->currentData().toInt();
    options.margin = m_margin->value();
    options.tiles = m_tiles->value();
    if (m_symmetry->currentIndex() > 0) {
        options.symmetryAxis = m_symmetry->currentIndex() - 1;
    }
    options.controlStrength = static_cast<float>(m_strength->value()) / 100.0f;
    return options;
}

} // namespace cumadh::app
