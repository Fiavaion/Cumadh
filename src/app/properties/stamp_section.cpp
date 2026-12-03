#include "app/properties/stamp_section.h"

#include "app/alpha_shelf.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace cumadh::app {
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

void showAlphaOnButton(QToolButton* button, const AlphaShelf& shelf, const QString& name,
                       const QString& noneText, const QString& what) {
    const AlphaShelf::Item* item = name.isEmpty() ? nullptr : shelf.find(name);
    const QString shown = item != nullptr ? item->name : noneText;
    button->setText(shown);
    button->setIcon(item != nullptr ? QIcon(QPixmap::fromImage(item->thumbnail)) : QIcon());
    //: %1 "Stamp" or "Stencil", %2 its name
    button->setAccessibleName(StampSection::tr("%1: %2").arg(what, shown));
    button->setAccessibleDescription(StampSection::tr("Press to choose another from the library"));
    button->setToolTip(item != nullptr && !item->description.isEmpty()
                           ? item->description
                           : StampSection::tr("Press to choose another from the library"));
}

StampSection::StampSection(StrokeController* strokes, AlphaShelf* stamps, QWidget* parent)
    : QWidget(parent), m_strokes(strokes), m_stamps(stamps) {
    setObjectName(QStringLiteral("properties.stamp"));

    m_button = new QToolButton(this);
    m_button->setObjectName(QStringLiteral("properties.stampButton"));
    m_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_button->setIconSize(QSize(AlphaShelf::kThumbnailSize / 2, AlphaShelf::kThumbnailSize / 2));
    m_button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_button->setFocusPolicy(Qt::StrongFocus); // a Tab stop, pressed with Space
    m_heading = new QLabel(this);
    m_heading->setWordWrap(true); // the right column may be narrow
    makeKeyboardReadable(m_heading);
    m_rotation = new QComboBox(this);
    m_rotation->addItems({tr("Fixed angle"), tr("Follow stroke"), tr("Random")});
    m_rotation->setAccessibleName(tr("Stamp rotation"));
    m_angle = spinBox(this, -360, 360, tr("°"), tr("Stamp angle in degrees"));
    m_scale = spinBox(this, 1, 1000, tr(" %"), tr("Stamp scale, percent of the brush"));
    m_randomRotation = spinBox(this, 0, 180, tr("°"), tr("Randomise rotation, degrees either way"));
    m_randomScale = spinBox(this, 0, 90, tr(" %"), tr("Randomise scale, percent either way"));
    m_randomStrength = spinBox(this, 0, 100, tr(" %"), tr("Randomise strength, percent"));
    m_randomFlip = new QCheckBox(tr("Random flip"), this);
    m_randomFlip->setToolTip(tr("Mirror the stamp left to right on a random half of the dabs"));
    m_invert = new QCheckBox(tr("Invert stamp"), this);
    m_fade = spinBox(this, 0, 100, tr(" %"), tr("Fade toward the stamp's edge, percent"));
    m_ownSpacing = new QCheckBox(tr("Stamp's own spacing"), this);
    m_ownSpacing->setToolTip(tr("Space the dabs by the stamp's spacing instead of the brush's"));
    m_spacing =
        spinBox(this, 1, 1000, tr(" % of the radius"), tr("Stamp spacing, percent of the brush radius"));

    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows); // a field under its label in a narrow column
    const auto row = [this, form](const QString& text, QWidget* field) {
        auto* label = new QLabel(text, this);
        label->setBuddy(field);
        form->addRow(label, field);
    };
    row(tr("Rotation:"), m_rotation);
    row(tr("Angle:"), m_angle);
    row(tr("Scale:"), m_scale);
    row(tr("Randomise rotation:"), m_randomRotation);
    row(tr("Randomise scale:"), m_randomScale);
    row(tr("Randomise strength:"), m_randomStrength);
    form->addRow(m_randomFlip);
    form->addRow(m_invert);
    row(tr("Fade:"), m_fade);
    form->addRow(m_ownSpacing);
    row(tr("Stamp spacing:"), m_spacing);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_button);
    layout->addWidget(m_heading);
    layout->addLayout(form);

    connect(m_button, &QToolButton::clicked, this, &StampSection::chooseRequested);
    connect(m_rotation, &QComboBox::currentIndexChanged, this, &StampSection::applyOptions);
    for (QSpinBox* box :
         {m_angle, m_scale, m_randomRotation, m_randomScale, m_randomStrength, m_fade, m_spacing}) {
        connect(box, &QSpinBox::valueChanged, this, &StampSection::applyOptions);
    }
    for (QCheckBox* box : {m_randomFlip, m_invert, m_ownSpacing}) {
        connect(box, &QCheckBox::toggled, this, &StampSection::applyOptions);
    }
    connect(m_strokes, &StrokeController::settingsChanged, this, &StampSection::sync);
    connect(m_stamps, &AlphaShelf::changed, this, &StampSection::sync);
    sync();
}

void StampSection::sync() {
    const sculpt::BrushPreset& preset = m_strokes->activePreset();
    const sculpt::StampOptions& stamp = preset.stamp;
    showAlphaOnButton(m_button, *m_stamps, stamp.enabled ? QString::fromStdString(stamp.image) : QString(),
                      tr("None (no stamp)"), tr("Stamp"));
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

void StampSection::applyOptions() {
    sculpt::StampOptions stamp = m_strokes->activePreset().stamp;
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

} // namespace cumadh::app
