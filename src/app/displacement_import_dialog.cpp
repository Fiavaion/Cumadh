#include "app/displacement_import_dialog.h"

#include "app/extract_maps_dialog.h"
#include "app/material_controller.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace cre::app {
namespace {

// The Type choices, in the combo box's order.
struct TypeChoice {
    bake::DisplacementKind kind;
    bake::VectorSpace space;
};
constexpr std::array<TypeChoice, 4> kTypes{{
    {bake::DisplacementKind::Scalar, bake::VectorSpace::AbsoluteTangent},
    {bake::DisplacementKind::Vector, bake::VectorSpace::AbsoluteTangent},
    {bake::DisplacementKind::Vector, bake::VectorSpace::RelativeTangent},
    // Cré's objects have no transform (ADR-017 World: the object's linear transform), so
    // world space is object space.
    {bake::DisplacementKind::Vector, bake::VectorSpace::Object},
}};

// The Type a file name Extract Texture Maps gave names, or -1.
int typeFromName(const QString& fileName) {
    for (std::size_t i = 0; i < kTypes.size(); ++i) {
        bake::MapRequest map;
        map.kind = kTypes[i].kind == bake::DisplacementKind::Scalar ? bake::MapKind::Displacement
                                                                    : bake::MapKind::VectorDisplacement;
        map.vectorSpace = kTypes[i].space;
        if (fileName.contains(QLatin1Char('_') + mapFileId(map) + QLatin1Char('.'), Qt::CaseInsensitive)) {
            return static_cast<int>(i);
        }
    }
    bake::MapRequest world;
    world.kind = bake::MapKind::VectorDisplacement;
    world.vectorSpace = bake::VectorSpace::World;
    return fileName.contains(QLatin1Char('_') + mapFileId(world) + QLatin1Char('.'), Qt::CaseInsensitive)
               ? 3
               : -1;
}

} // namespace

DisplacementImportDialog::DisplacementImportDialog(const QString& objectName, std::size_t levels,
                                                   std::size_t shownLevel, const QString& folder,
                                                   QWidget* parent)
    : QDialog(parent), m_folder(folder) {
    setWindowTitle(tr("Import Displacement Map as Layer"));
    setObjectName(QStringLiteral("dialog.importDisplacement"));
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Add a new sculpt layer to %1 that holds the detail of a displacement or "
                                "vector displacement map, read through the model's UVs. Edit > Undo "
                                "removes it.")
                                 .arg(objectName),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* form = new QFormLayout;
    m_path = new QLineEdit(this);
    m_path->setAccessibleName(tr("Map file"));
    m_path->setToolTip(tr("An EXR, TIFF or PNG image, or a UDIM tile set as name.<UDIM>.exr"));
    auto* browse = new QPushButton(tr("Bro&wse…"), this);
    browse->setAccessibleName(tr("Browse for the map file"));
    auto* pathRow = new QHBoxLayout;
    pathRow->addWidget(m_path, 1);
    pathRow->addWidget(browse);

    m_type = new QComboBox(this);
    m_type->addItem(tr("Displacement (along the normal)"));
    m_type->addItem(tr("Vector displacement, absolute tangent"));
    m_type->addItem(tr("Vector displacement, relative tangent (Cré)"));
    m_type->addItem(tr("Vector displacement, object or world"));
    m_type->setCurrentIndex(1);
    m_type->setAccessibleName(tr("Map type"));
    m_type->setToolTip(tr("What the map's values mean: the type and space it was extracted with"));

    m_midpoint = new QDoubleSpinBox(this);
    m_midpoint->setRange(-1.0, 1.0);
    m_midpoint->setDecimals(3);
    m_midpoint->setSingleStep(0.5);
    m_midpoint->setAccessibleName(tr("Midpoint"));
    m_midpoint->setToolTip(
        tr("The map value that means no displacement: 0 for 32-bit maps, 0.5 for most 8 and 16-bit maps"));

    m_scale = new QDoubleSpinBox(this);
    m_scale->setRange(-1000.0, 1000.0);
    m_scale->setDecimals(4);
    m_scale->setSingleStep(0.1);
    m_scale->setValue(1.0);
    m_scale->setAccessibleName(tr("Scale"));
    m_scale->setToolTip(tr("Object units per unit of the map; negative turns the detail inside out"));

    m_baseLevel = new QSpinBox(this);
    m_baseLevel->setRange(0, static_cast<int>(levels) - 2);
    m_baseLevel->setAccessibleName(tr("Level the map was made on"));
    m_baseLevel->setToolTip(tr("The level the map was extracted against; maps from Mudbox and Cré are "
                               "usually made on level 0"));

    m_level = new QSpinBox(this);
    m_level->setRange(1, static_cast<int>(levels) - 1);
    m_level->setValue(
        static_cast<int>(std::clamp<std::size_t>(shownLevel == 0 ? levels - 1 : shownLevel, 1, levels - 1)));
    m_level->setAccessibleName(tr("Apply to level"));
    m_level->setToolTip(tr("The level the new layer goes on: the level the map was extracted from"));

    m_smoothUvs = new QCheckBox(tr("Smooth &UVs, as at extraction"), this);
    m_smoothUvs->setChecked(true);
    m_smoothUvs->setToolTip(tr("Whether the map was extracted with Smooth Target UVs (the default)"));

    m_name = new QLineEdit(this);
    m_name->setAccessibleName(tr("Layer name"));

    form->addRow(tr("Map &file:"), pathRow);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(pathRow))) {
        label->setBuddy(m_path);
    }
    form->addRow(tr("&Type:"), m_type);
    form->addRow(tr("&Midpoint:"), m_midpoint);
    form->addRow(tr("&Scale:"), m_scale);
    form->addRow(tr("Map made on &level:"), m_baseLevel);
    form->addRow(tr("&Apply to level:"), m_level);
    form->addRow(QString(), m_smoothUvs);
    form->addRow(tr("Layer &name:"), m_name);
    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_import = buttons->button(QDialogButtonBox::Ok);
    m_import->setText(tr("&Import"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(browse, &QPushButton::clicked, this, &DisplacementImportDialog::browse);
    connect(m_path, &QLineEdit::textChanged, this, &DisplacementImportDialog::syncControls);
    connect(m_level, &QSpinBox::valueChanged, this, &DisplacementImportDialog::syncControls);
    connect(m_name, &QLineEdit::textEdited, this, [this] { m_nameTyped = true; });
    syncControls();
}

void DisplacementImportDialog::syncControls() {
    m_baseLevel->setMaximum(m_level->value() - 1);
    m_import->setEnabled(!m_path->text().trimmed().isEmpty());
}

void DisplacementImportDialog::browse() {
    const QString file = QFileDialog::getOpenFileName(this, tr("Displacement Map"), m_folder,
                                                      tr("Images (*.exr *.tif *.tiff *.png);;All files (*)"));
    if (!file.isEmpty()) {
        setPath(file);
    }
}

void DisplacementImportDialog::setPath(const QString& path) {
    // One tile of a set stands for the set (as Load Texture… takes it).
    const QString chosen = MaterialController::udimPatternFor(path);
    m_path->setText(chosen);
    m_folder = QFileInfo(path).absolutePath();
    const QString name = QFileInfo(path).fileName();
    if (const int type = typeFromName(name); type >= 0) {
        m_type->setCurrentIndex(type);
    }
    if (!m_nameTyped) {
        m_name->setText(QFileInfo(chosen).completeBaseName().remove(QStringLiteral(".<UDIM>")));
    }
}

DisplacementImportRequest DisplacementImportDialog::request() const {
    DisplacementImportRequest request;
    request.path = m_path->text().trimmed();
    const TypeChoice& type = kTypes[static_cast<std::size_t>(std::max(0, m_type->currentIndex()))];
    request.settings.kind = type.kind;
    request.settings.space = type.space;
    request.settings.midpoint = static_cast<float>(m_midpoint->value());
    request.settings.scale = static_cast<float>(m_scale->value());
    request.settings.baseLevel = static_cast<std::size_t>(m_baseLevel->value());
    request.settings.level = static_cast<std::size_t>(m_level->value());
    request.settings.smoothUVs = m_smoothUvs->isChecked();
    request.layerName = m_name->text().trimmed();
    if (request.layerName.isEmpty()) {
        request.layerName = QFileInfo(request.path).completeBaseName().remove(QStringLiteral(".<UDIM>"));
    }
    return request;
}

} // namespace cre::app
