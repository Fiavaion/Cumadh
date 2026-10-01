#include "app/stamp_dock.h"

#include "app/alpha_list.h"
#include "app/alpha_shelf.h"
#include "app/scroll_focus.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace cre::app {
namespace {

QSpinBox* spinBox(QWidget* parent, int minimum, int maximum, const QString& suffix, const QString& name) {
    auto* box = new QSpinBox(parent);
    box->setRange(minimum, maximum);
    box->setSuffix(suffix);
    box->setAccessibleName(name);
    return box;
}

int percent(float fraction) { return static_cast<int>(std::lround(fraction * 100.0f)); }

} // namespace

StampDock::StampDock(StrokeController* strokes, AlphaShelf* stamps, QWidget* parent)
    : QDockWidget(tr("Stamps"), parent), m_strokes(strokes), m_stamps(stamps) {
    setObjectName(QStringLiteral("dock.stamps"));
    auto* contents = new QWidget(this);

    m_list = makeAlphaList(contents, tr("Stamps"));
    m_add = new QPushButton(tr("Add Images…"), contents);
    m_add->setToolTip(tr("Copy PNG or TIFF images into your stamp folder and list them here"));

    m_heading = new QLabel(contents);
    makeKeyboardReadable(m_heading);
    m_rotation = new QComboBox(contents);
    m_rotation->addItems({tr("Fixed angle"), tr("Follow stroke"), tr("Random")});
    m_rotation->setAccessibleName(tr("Stamp rotation"));
    m_angle = spinBox(contents, -360, 360, tr("°"), tr("Stamp angle in degrees"));
    m_scale = spinBox(contents, 1, 1000, tr(" %"), tr("Stamp scale, percent of the brush"));
    m_randomRotation = spinBox(contents, 0, 180, tr("°"), tr("Randomize rotation, degrees either way"));
    m_randomScale = spinBox(contents, 0, 90, tr(" %"), tr("Randomize scale, percent either way"));
    m_randomStrength = spinBox(contents, 0, 100, tr(" %"), tr("Randomize strength, percent"));
    m_randomFlip = new QCheckBox(tr("Random flip"), contents);
    m_randomFlip->setToolTip(tr("Mirror the stamp left to right on a random half of the dabs"));
    m_invert = new QCheckBox(tr("Invert stamp"), contents);
    m_fade = spinBox(contents, 0, 100, tr(" %"), tr("Fade toward the stamp's edge, percent"));
    m_ownSpacing = new QCheckBox(tr("Stamp's own spacing"), contents);
    m_ownSpacing->setToolTip(tr("Space the dabs by the stamp's spacing instead of the brush's"));
    m_spacing =
        spinBox(contents, 1, 1000, tr(" % of the radius"), tr("Stamp spacing, percent of the brush radius"));

    auto* form = new QFormLayout;
    const auto row = [contents, form](const QString& text, QWidget* field) {
        auto* label = new QLabel(text, contents);
        label->setBuddy(field);
        form->addRow(label, field);
    };
    row(tr("Rotation:"), m_rotation);
    row(tr("Angle:"), m_angle);
    row(tr("Scale:"), m_scale);
    row(tr("Randomize rotation:"), m_randomRotation);
    row(tr("Randomize scale:"), m_randomScale);
    row(tr("Randomize strength:"), m_randomStrength);
    form->addRow(m_randomFlip);
    form->addRow(m_invert);
    row(tr("Fade:"), m_fade);
    form->addRow(m_ownSpacing);
    row(tr("Stamp spacing:"), m_spacing);

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_add);
    layout->addWidget(m_heading);
    layout->addLayout(form);
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus);
    setWidget(scroll);
    keepFocusInView(scroll);

    connect(m_list, &QListWidget::currentRowChanged, this, &StampDock::chooseRow);
    connect(m_add, &QPushButton::clicked, this, &StampDock::addImages);
    connect(m_rotation, &QComboBox::currentIndexChanged, this, &StampDock::applyOptions);
    for (QSpinBox* box :
         {m_angle, m_scale, m_randomRotation, m_randomScale, m_randomStrength, m_fade, m_spacing}) {
        connect(box, &QSpinBox::valueChanged, this, &StampDock::applyOptions);
    }
    for (QCheckBox* box : {m_randomFlip, m_invert, m_ownSpacing}) {
        connect(box, &QCheckBox::toggled, this, &StampDock::applyOptions);
    }
    connect(m_strokes, &StrokeController::settingsChanged, this, &StampDock::sync);
    connect(m_stamps, &AlphaShelf::changed, this, &StampDock::fillList);
    fillList();
    keepKeysForWidgets(contents);
}

void StampDock::fillList() {
    fillAlphaList(m_list, *m_stamps, tr("None (no stamp)"));
    sync();
}

void StampDock::sync() {
    const sculpt::BrushPreset& preset = m_strokes->preset(m_strokes->brush());
    const sculpt::StampOptions& stamp = preset.stamp;
    {
        const QSignalBlocker blocker(m_list);
        selectAlphaRow(m_list, stamp.enabled ? QString::fromStdString(stamp.image) : QString());
    }
    m_heading->setText(
        tr("Stamp options of the %1 brush%2")
            .arg(brushName(m_strokes->brush()), stamp.enabled ? QString() : tr(" (no stamp in use)")));
    const QSignalBlocker a(m_rotation);
    const QSignalBlocker b(m_angle);
    const QSignalBlocker c(m_scale);
    const QSignalBlocker d(m_randomRotation);
    const QSignalBlocker e(m_randomScale);
    const QSignalBlocker f(m_randomStrength);
    const QSignalBlocker g(m_randomFlip);
    const QSignalBlocker h(m_invert);
    const QSignalBlocker i(m_fade);
    const QSignalBlocker j(m_ownSpacing);
    const QSignalBlocker k(m_spacing);
    m_rotation->setCurrentIndex(static_cast<int>(stamp.rotation));
    m_angle->setValue(static_cast<int>(std::lround(stamp.angle)));
    m_angle->setEnabled(stamp.rotation != sculpt::StampRotation::Random); // a random angle replaces it
    m_scale->setValue(percent(stamp.scale));
    m_randomRotation->setValue(static_cast<int>(std::lround(stamp.randomRotation)));
    m_randomRotation->setEnabled(stamp.rotation != sculpt::StampRotation::Random);
    m_randomScale->setValue(percent(stamp.randomScale));
    m_randomStrength->setValue(percent(stamp.randomStrength));
    m_randomFlip->setChecked(stamp.randomFlip);
    m_invert->setChecked(stamp.invert);
    m_fade->setValue(percent(stamp.fade));
    m_ownSpacing->setChecked(stamp.overrideSpacing);
    m_spacing->setValue(percent(stamp.spacing));
    m_spacing->setEnabled(stamp.overrideSpacing);
}

void StampDock::chooseRow(int row) {
    sculpt::StampOptions stamp = m_strokes->preset(m_strokes->brush()).stamp;
    const QString name = alphaNameAt(m_list, row);
    stamp.enabled = !name.isEmpty(); // §3 Use Stamp
    if (stamp.enabled) {
        stamp.image = name.toStdString();
    }
    m_strokes->setStamp(stamp);
    sync(); // the heading says whether a stamp is in use, even when nothing else changed
}

void StampDock::applyOptions() {
    sculpt::StampOptions stamp = m_strokes->preset(m_strokes->brush()).stamp;
    stamp.rotation = static_cast<sculpt::StampRotation>(m_rotation->currentIndex());
    stamp.angle = static_cast<float>(m_angle->value());
    stamp.scale = static_cast<float>(m_scale->value()) / 100.0f;
    stamp.randomRotation = static_cast<float>(m_randomRotation->value());
    stamp.randomScale = static_cast<float>(m_randomScale->value()) / 100.0f;
    stamp.randomStrength = static_cast<float>(m_randomStrength->value()) / 100.0f;
    stamp.randomFlip = m_randomFlip->isChecked();
    stamp.invert = m_invert->isChecked();
    stamp.fade = static_cast<float>(m_fade->value()) / 100.0f;
    stamp.overrideSpacing = m_ownSpacing->isChecked();
    stamp.spacing = static_cast<float>(m_spacing->value()) / 100.0f;
    m_strokes->setStamp(stamp);
}

void StampDock::addImages() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Stamp Images"), QString(),
                                                            tr("Images (*.png *.tif *.tiff *.exr)"));
    if (files.isEmpty()) {
        return;
    }
    QString error;
    m_stamps->addUserImages(files, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Add Stamp Images"), error);
    }
}

} // namespace cre::app
