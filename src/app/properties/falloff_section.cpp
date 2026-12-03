#include "app/properties/falloff_section.h"

#include "app/curve_editor.h"
#include "app/stroke_controller.h"
#include "sculpt/ops/brush_op.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

// The preset's name in the interface language (falloffPresets() names are English ids).
QString presetName(std::string_view id) {
    if (id == "smooth")
        return FalloffSection::tr("Smooth");
    if (id == "linear")
        return FalloffSection::tr("Linear");
    if (id == "soft")
        return FalloffSection::tr("Soft");
    if (id == "dome")
        return FalloffSection::tr("Dome");
    if (id == "sharp")
        return FalloffSection::tr("Sharp");
    if (id == "needle")
        return FalloffSection::tr("Needle");
    if (id == "plateau")
        return FalloffSection::tr("Plateau");
    if (id == "hard")
        return FalloffSection::tr("Hard Edge");
    if (id == "flat")
        return FalloffSection::tr("Flat");
    if (id == "terrace")
        return FalloffSection::tr("Terrace");
    if (id == "ring")
        return FalloffSection::tr("Ring");
    if (id == "rim")
        return FalloffSection::tr("Rim");
    return QString::fromLatin1(id.data(), static_cast<qsizetype>(id.size()));
}

} // namespace

FalloffSection::FalloffSection(StrokeController* strokes, QWidget* parent)
    : QWidget(parent), m_strokes(strokes) {
    setObjectName(QStringLiteral("properties.falloff"));

    m_curve = new QComboBox(this);
    m_curve->addItem(tr("Falloff"));
    m_curve->addItem(tr("Strength on pressure"));
    m_curve->addItem(tr("Size on pressure"));
    m_curve->setAccessibleName(tr("Curve to edit"));

    m_editor = new CurveEditor(this);

    m_preset = new QComboBox(this);
    for (const sculpt::FalloffPreset& preset : sculpt::falloffPresets()) {
        m_preset->addItem(presetName(preset.id));
    }
    //: The falloff preset list's entry for a curve that matches no preset
    m_preset->addItem(tr("Custom")); // last: shown, not chosen (applyPreset ignores it)
    m_preset->setAccessibleName(tr("Falloff preset"));
    m_reset = new QPushButton(tr("Rese&t"), this);
    m_reset->setAccessibleName(tr("Reset the curve"));
    m_reset->setFocusPolicy(Qt::StrongFocus);

    m_strengthOnPressure = new QCheckBox(tr("Strength on pressure"), this);
    m_sizeOnPressure = new QCheckBox(tr("Size on pressure"), this);

    auto* curveLabel = new QLabel(tr("C&urve:"), this);
    curveLabel->setBuddy(m_curve);
    auto* presetLabel = new QLabel(tr("&Preset:"), this);
    presetLabel->setBuddy(m_preset);
    auto* form = new QFormLayout;
    form->addRow(curveLabel, m_curve);
    auto* presetRow = new QHBoxLayout;
    presetRow->addWidget(m_preset, 1);
    presetRow->addWidget(m_reset);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_editor);
    auto* presetForm = new QFormLayout;
    presetForm->addRow(presetLabel, presetRow);
    layout->addLayout(presetForm);
    layout->addWidget(m_strengthOnPressure);
    layout->addWidget(m_sizeOnPressure);
    layout->setContentsMargins(0, 0, 0, 0);

    connect(m_curve, &QComboBox::currentIndexChanged, this, &FalloffSection::sync);
    connect(m_editor, &CurveEditor::curveEdited, this, &FalloffSection::applyEdit);
    connect(m_preset, &QComboBox::activated, this, &FalloffSection::applyPreset);
    connect(m_reset, &QPushButton::clicked, this, &FalloffSection::reset);
    connect(m_strengthOnPressure, &QCheckBox::toggled, this, [this](bool on) {
        sculpt::PressureMapping mapping = m_strokes->activePreset().strengthOnPressure;
        mapping.enabled = on;
        m_strokes->setStrengthOnPressure(mapping);
    });
    connect(m_sizeOnPressure, &QCheckBox::toggled, this, [this](bool on) {
        sculpt::PressureMapping mapping = m_strokes->activePreset().sizeOnPressure;
        mapping.enabled = on;
        m_strokes->setSizeOnPressure(mapping);
    });
    connect(m_strokes, &StrokeController::settingsChanged, this, &FalloffSection::sync);
    sync();
}

FalloffSection::Curve FalloffSection::shownCurve() const {
    return static_cast<Curve>(m_curve->currentIndex());
}

void FalloffSection::sync() {
    const sculpt::BrushPreset& preset = m_strokes->activePreset();
    const QString brush = brushName(m_strokes->brush());
    const sculpt::FalloffCurve* shown = &preset.falloff;
    switch (shownCurve()) {
    case Curve::Falloff:
        m_editor->setLabels(tr("%1 falloff curve").arg(brush), tr("distance"), tr("weight"));
        break;
    case Curve::StrengthOnPressure:
        shown = &preset.strengthOnPressure.curve;
        m_editor->setLabels(tr("%1 strength on pressure curve").arg(brush), tr("pressure"), tr("strength"));
        break;
    case Curve::SizeOnPressure:
        shown = &preset.sizeOnPressure.curve;
        m_editor->setLabels(tr("%1 size on pressure curve").arg(brush), tr("pressure"), tr("size"));
        break;
    }
    m_editor->setPreviewDisc(shownCurve() == Curve::Falloff);
    if (!(m_editor->curve() == *shown)) {
        m_editor->setCurve(*shown); // not while it is the editor's own edit coming back
    }
    // The preset the shown falloff equals, else Custom (the last entry).
    const auto& presets = sculpt::falloffPresets();
    int match = static_cast<int>(presets.size());
    for (std::size_t k = 0; k < presets.size() && shownCurve() == Curve::Falloff; ++k) {
        if (presets[k].curve == *shown) {
            match = static_cast<int>(k);
            break;
        }
    }
    {
        const QSignalBlocker block(m_preset);
        m_preset->setCurrentIndex(match);
    }
    m_preset->setEnabled(shownCurve() == Curve::Falloff);
    const QSignalBlocker a(m_strengthOnPressure);
    const QSignalBlocker b(m_sizeOnPressure);
    m_strengthOnPressure->setChecked(preset.strengthOnPressure.enabled);
    m_sizeOnPressure->setChecked(preset.sizeOnPressure.enabled);
}

void FalloffSection::applyEdit() {
    const sculpt::FalloffCurve curve = m_editor->curve();
    const sculpt::BrushPreset& preset = m_strokes->activePreset();
    switch (shownCurve()) {
    case Curve::Falloff: m_strokes->setFalloff(curve); break;
    case Curve::StrengthOnPressure: {
        sculpt::PressureMapping mapping = preset.strengthOnPressure;
        mapping.curve = curve;
        m_strokes->setStrengthOnPressure(mapping);
        break;
    }
    case Curve::SizeOnPressure: {
        sculpt::PressureMapping mapping = preset.sizeOnPressure;
        mapping.curve = curve;
        m_strokes->setSizeOnPressure(mapping);
        break;
    }
    }
}

void FalloffSection::applyPreset(int index) {
    const auto& presets = sculpt::falloffPresets();
    if (shownCurve() == Curve::Falloff && index >= 0 && index < static_cast<int>(presets.size())) {
        m_strokes->setFalloff(presets[static_cast<std::size_t>(index)].curve);
    }
}

void FalloffSection::reset() {
    // §4 "reset": the brush's own default falloff, or the straight pressure mapping.
    const sculpt::BrushPreset defaults = sculpt::defaultBrushPreset(m_strokes->brush());
    const sculpt::BrushPreset& preset = m_strokes->activePreset();
    switch (shownCurve()) {
    case Curve::Falloff: m_strokes->setFalloff(defaults.falloff); break;
    case Curve::StrengthOnPressure: {
        sculpt::PressureMapping mapping = preset.strengthOnPressure;
        mapping.curve = defaults.strengthOnPressure.curve;
        m_strokes->setStrengthOnPressure(mapping);
        break;
    }
    case Curve::SizeOnPressure: {
        sculpt::PressureMapping mapping = preset.sizeOnPressure;
        mapping.curve = defaults.sizeOnPressure.curve;
        m_strokes->setSizeOnPressure(mapping);
        break;
    }
    }
}

} // namespace cumadh::app
