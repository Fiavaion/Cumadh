#include "app/lights_dock.h"

#include "app/colour_button.h"
#include "app/lighting_controller.h"
#include "app/scroll_focus.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

QDoubleSpinBox* numberBox(QWidget* parent, const QString& name, double minimum, double maximum, int decimals,
                          double step, const QString& suffix) {
    auto* box = new QDoubleSpinBox(parent);
    box->setRange(minimum, maximum);
    box->setDecimals(decimals);
    box->setSingleStep(step);
    box->setSuffix(suffix);
    box->setAccessibleName(name);
    box->setKeyboardTracking(false); // typed digits apply on Enter or leaving the box
    return box;
}

} // namespace

LightsDock::LightsDock(LightingController* lighting, QAction* litAction, QWidget* parent)
    : QDockWidget(tr("Lights"), parent), m_lighting(lighting) {
    setObjectName(QStringLiteral("dock.lights"));
    auto* contents = new QWidget(this);

    m_lit = new QCheckBox(tr("Lit shading (PBR)"), contents);
    m_lit->setToolTip(tr("Shade with materials, these lights and the environment instead of the matcap"));
    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_lit);
    layout->addWidget(makeLight(RigLight::Key, tr("Key light"), contents));
    layout->addWidget(makeLight(RigLight::Fill, tr("Fill light"), contents));
    layout->addWidget(makeLight(RigLight::Rim, tr("Rim light"), contents));
    m_follow = new QCheckBox(tr("Lights follow the camera"), contents);
    m_follow->setToolTip(
        tr("On: directions are relative to the view, so the model stays lit as you tumble. Off: "
           "they are fixed in the scene."));
    layout->addWidget(m_follow);

    auto* environment = new QGroupBox(tr("Environment"), contents);
    m_environment = new QLabel(environment);
    m_environment->setWordWrap(true);
    makeKeyboardReadable(m_environment);
    m_environment->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // wraps: no width of its own
    auto* load = new QPushButton(tr("Load Environment…"), environment);
    load->setToolTip(tr("Light the model with a panorama image (an equirectangular EXR or HDR TIFF)"));
    auto* studio = new QPushButton(tr("Default Studio"), environment);
    studio->setToolTip(tr("Use the studio environment that comes with Cumadh"));
    m_rotation = numberBox(environment, tr("Environment rotation"), -180.0, 180.0, 1, 5.0, tr("°"));
    m_rotation->setWrapping(true);
    m_environmentIntensity =
        numberBox(environment, tr("Environment intensity"), 0.0, 100.0, 2, 0.1, QString());
    auto* buttons = new QVBoxLayout; // stacked: the panel stays as narrow as its neighbours
    buttons->addWidget(load);
    buttons->addWidget(studio);
    auto* environmentForm = new QFormLayout(environment);
    // Fields grow to the row's width, as in every Qt style but macOS's, which keeps them at their
    // size hint: the wrapped label beside them asks for no width (QSizePolicy::Ignored), so on
    // macOS it was 0 pixels wide and its text never showed.
    environmentForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    environmentForm->addRow(m_environment);
    environmentForm->addRow(buttons);
    environmentForm->addRow(tr("Rotation:"), m_rotation);
    environmentForm->addRow(tr("Intensity:"), m_environmentIntensity);
    layout->addWidget(environment);

    m_exposure = numberBox(contents, tr("Exposure"), -10.0, 10.0, 2, 0.25, tr(" EV"));
    m_exposure->setToolTip(tr("Brightens (positive) or darkens (negative) everything, in stops"));
    m_toneMapping = new QCheckBox(tr("Tone mapping"), contents);
    m_toneMapping->setToolTip(tr("Roll bright highlights off softly instead of clipping them"));
    auto* exposureForm = new QFormLayout;
    exposureForm->addRow(tr("Exposure:"), m_exposure);
    exposureForm->addRow(m_toneMapping);
    layout->addLayout(exposureForm);
    auto* loadRig = new QPushButton(tr("Load Lights…"), contents);
    auto* saveRig = new QPushButton(tr("Save Lights…"), contents);
    auto* files = new QVBoxLayout; // stacked: the panel stays as narrow as its neighbours
    files->addWidget(loadRig);
    files->addWidget(saveRig);
    layout->addLayout(files);
    layout->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus);
    setWidget(scroll);
    keepFocusInView(scroll);

    // The check box and View > Lit Shading are one setting.
    connect(m_lit, &QCheckBox::toggled, litAction, [litAction](bool on) {
        if (litAction->isChecked() != on) {
            litAction->trigger();
        }
    });
    connect(m_follow, &QCheckBox::toggled, this,
            [this](bool on) { edit([on](LightRig& r) { r.followCamera = on; }); });
    connect(load, &QPushButton::clicked, this, &LightsDock::loadEnvironment);
    connect(studio, &QPushButton::clicked, this, [this] { m_lighting->setEnvironmentFile(QString()); });
    connect(m_rotation, &QDoubleSpinBox::valueChanged, this, [this](double degrees) {
        edit([degrees](LightRig& r) { r.environmentRotationDegrees = static_cast<float>(degrees); });
    });
    connect(m_environmentIntensity, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        edit([value](LightRig& r) { r.environmentIntensity = static_cast<float>(value); });
    });
    connect(m_exposure, &QDoubleSpinBox::valueChanged, this,
            [this](double ev) { edit([ev](LightRig& r) { r.exposure = static_cast<float>(ev); }); });
    connect(m_toneMapping, &QCheckBox::toggled, this,
            [this](bool on) { edit([on](LightRig& r) { r.toneMapping = on; }); });
    connect(loadRig, &QPushButton::clicked, this, &LightsDock::loadRig);
    connect(saveRig, &QPushButton::clicked, this, &LightsDock::saveRig);
    connect(m_lighting, &LightingController::changed, this, &LightsDock::sync);
    connect(m_lighting, &LightingController::environmentChanged, this, &LightsDock::sync);
    sync();
    keepKeysForWidgets(contents);
}

QGroupBox* LightsDock::makeLight(RigLight light, const QString& title, QWidget* parent) {
    LightControls& controls = m_lights[static_cast<std::size_t>(light)];
    controls.group = new QGroupBox(title, parent);
    controls.group->setCheckable(true); // the light on or off
    controls.group->setAccessibleName(title);
    controls.colour = new ColourButton(tr("%1 colour").arg(title), controls.group);
    controls.intensity =
        numberBox(controls.group, tr("%1 intensity").arg(title), 0.0, 100.0, 2, 0.1, QString());
    controls.azimuth = numberBox(controls.group, tr("%1 azimuth").arg(title), -180.0, 180.0, 1, 5.0, tr("°"));
    controls.azimuth->setWrapping(true);
    controls.azimuth->setToolTip(
        tr("Around the view: 0 from the camera, 90 from the right, 180 from behind"));
    controls.elevation =
        numberBox(controls.group, tr("%1 elevation").arg(title), -90.0, 90.0, 1, 5.0, tr("°"));
    controls.elevation->setToolTip(tr("Up from the horizon: 90 straight above, -90 straight below"));
    auto* form = new QFormLayout(controls.group);
    form->addRow(tr("Colour:"), controls.colour);
    form->addRow(tr("Intensity:"), controls.intensity);
    form->addRow(tr("Azimuth:"), controls.azimuth);
    form->addRow(tr("Elevation:"), controls.elevation);

    const std::size_t i = static_cast<std::size_t>(light);
    connect(controls.group, &QGroupBox::toggled, this,
            [this, i](bool on) { edit([i, on](LightRig& r) { r.lights[i].enabled = on; }); });
    connect(controls.colour, &ColourButton::colourPicked, this,
            [this, i](Vec3 colour) { edit([i, colour](LightRig& r) { r.lights[i].colour = colour; }); });
    connect(controls.intensity, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
        edit([i, value](LightRig& r) { r.lights[i].intensity = static_cast<float>(value); });
    });
    connect(controls.azimuth, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
        edit([i, value](LightRig& r) { r.lights[i].azimuthDegrees = static_cast<float>(value); });
    });
    connect(controls.elevation, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
        edit([i, value](LightRig& r) { r.lights[i].elevationDegrees = static_cast<float>(value); });
    });
    return controls.group;
}

void LightsDock::edit(const std::function<void(LightRig&)>& change) {
    LightRig rig = m_lighting->rig();
    change(rig);
    m_lighting->setRig(rig);
}

void LightsDock::sync() {
    const LightRig& rig = m_lighting->rig();
    const QSignalBlocker a(m_lit);
    const QSignalBlocker b(m_follow);
    const QSignalBlocker c(m_rotation);
    const QSignalBlocker d(m_environmentIntensity);
    const QSignalBlocker e(m_exposure);
    const QSignalBlocker f(m_toneMapping);
    m_lit->setChecked(m_lighting->shading() == render::ShadingMode::Lit);
    for (std::size_t i = 0; i < kRigLightCount; ++i) {
        const LightControls& controls = m_lights[i];
        const DirectionalLight& light = rig.lights[i];
        const QSignalBlocker g(controls.group);
        const QSignalBlocker h(controls.intensity);
        const QSignalBlocker j(controls.azimuth);
        const QSignalBlocker k(controls.elevation);
        controls.group->setChecked(light.enabled);
        controls.colour->setColour(light.colour);
        controls.intensity->setValue(light.intensity);
        controls.azimuth->setValue(light.azimuthDegrees);
        controls.elevation->setValue(light.elevationDegrees);
    }
    m_follow->setChecked(rig.followCamera);
    m_rotation->setValue(rig.environmentRotationDegrees);
    m_environmentIntensity->setValue(rig.environmentIntensity);
    m_exposure->setValue(rig.exposure);
    m_toneMapping->setChecked(rig.toneMapping);
    const QString name = m_lighting->environmentName();
    m_environment->setText(m_lighting->environmentBusy() ? tr("Preparing the environment…")
                           : name.isEmpty()              ? tr("No environment")
                                                         : tr("Shown: %1").arg(name));
}

void LightsDock::loadEnvironment() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Load Environment"), m_lastDirectory,
                                                      tr("Panoramas (*.exr *.tif *.tiff *.hdr *.png *.jpg)"));
    if (path.isEmpty()) {
        return;
    }
    m_lastDirectory = QFileInfo(path).absolutePath();
    m_lighting->setEnvironmentFile(path);
    sync();
}

void LightsDock::loadRig() {
    const QString path =
        QFileDialog::getOpenFileName(this, tr("Load Lights"), m_lastDirectory, tr("Cumadh lights (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    m_lastDirectory = QFileInfo(path).absolutePath();
    QString error;
    if (!m_lighting->loadRig(path, &error)) {
        QMessageBox::warning(this, tr("Load Lights"), error);
    }
}

void LightsDock::saveRig() {
    const QString path =
        QFileDialog::getSaveFileName(this, tr("Save Lights"), m_lastDirectory, tr("Cumadh lights (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    m_lastDirectory = QFileInfo(path).absolutePath();
    QString error;
    if (!m_lighting->saveRig(path, &error)) {
        QMessageBox::warning(this, tr("Save Lights"), error);
    }
}

} // namespace cumadh::app
