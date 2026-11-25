#include "app/extract_maps_dialog.h"

#include "app/length_spin_box.h"
#include "app/qt_paths.h"
#include "app/scroll_focus.h"
#include "app/widget_keys.h"
#include "core/image/udim.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace cumadh::app {

namespace {

const char* spaceId(bake::VectorSpace space) {
    switch (space) {
    case bake::VectorSpace::AbsoluteTangent: return "absolute_tangent";
    case bake::VectorSpace::RelativeTangent: return "tangent";
    case bake::VectorSpace::Object: return "object";
    case bake::VectorSpace::World: return "world";
    }
    return "absolute_tangent";
}

const char* extensionOf(MapFormat format) {
    switch (format) {
    case MapFormat::Exr: return "exr";
    case MapFormat::Tiff: return "tif";
    case MapFormat::Png: return "png";
    }
    return "exr";
}

// The UDIM list typed by the user ("1001, 1002 1011"), or nothing if it is not one.
std::optional<std::vector<uint32_t>> parseUdims(const QString& text) {
    std::vector<uint32_t> udims;
    for (const QString& part :
         text.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
        bool ok = false;
        const uint32_t udim = part.toUInt(&ok);
        if (!ok || !validUdim(static_cast<int>(udim))) {
            return std::nullopt;
        }
        udims.push_back(udim);
    }
    std::sort(udims.begin(), udims.end());
    udims.erase(std::unique(udims.begin(), udims.end()), udims.end());
    return udims;
}

QComboBox* combo(QWidget* parent, const QString& name, const QStringList& items, int current = 0) {
    auto* box = new QComboBox(parent);
    box->setObjectName(name);
    box->addItems(items);
    box->setCurrentIndex(current);
    // A long model name must not widen the dialog past a small screen (dialog_fit_checks.h).
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(16);
    return box;
}

// `text` with a zero-width space after each '_' and '.', so long file names can wrap
// inside a word-wrapped label instead of widening it.
QString breakable(QString text) {
    text.replace(QLatin1Char('_'), QStringLiteral("_​"));
    text.replace(QLatin1Char('.'), QStringLiteral(".​"));
    return text;
}

QCheckBox* check(QWidget* parent, const QString& name, const QString& text, bool on) {
    auto* box = new QCheckBox(text, parent);
    box->setObjectName(name);
    box->setChecked(on);
    return box;
}

QDoubleSpinBox* number(QWidget* parent, const QString& name, double min, double max, double value,
                       int decimals) {
    auto* spin = new QDoubleSpinBox(parent);
    spin->setObjectName(name);
    spin->setRange(min, max);
    spin->setDecimals(decimals);
    spin->setValue(value);
    return spin;
}

// A world length (length_units.h): `min`, `max`, `value` and `decimals` in scene units.
LengthSpinBox* length(QWidget* parent, const QString& name, double min, double max, double value,
                      int decimals) {
    auto* spin = new LengthSpinBox(min, max, decimals, parent);
    spin->setObjectName(name);
    spin->setLength(value);
    return spin;
}

QSpinBox* whole(QWidget* parent, const QString& name, int min, int max, int value) {
    auto* spin = new QSpinBox(parent);
    spin->setObjectName(name);
    spin->setRange(min, max);
    spin->setValue(value);
    return spin;
}

} // namespace

QString mapFileId(const bake::MapRequest& map) {
    switch (map.kind) {
    case bake::MapKind::TangentNormal: return QStringLiteral("normal_tangent");
    case bake::MapKind::ObjectNormal: return QStringLiteral("normal_object");
    case bake::MapKind::Displacement: return QStringLiteral("displacement");
    case bake::MapKind::VectorDisplacement:
        return QStringLiteral("vdm_") + QString::fromLatin1(spaceId(map.vectorSpace));
    case bake::MapKind::AmbientOcclusion: return QStringLiteral("ao");
    case bake::MapKind::Cavity: return QStringLiteral("cavity");
    }
    return QStringLiteral("map");
}

QString mapFileName(const ExtractRequest& request, const bake::MapRequest& map) {
    return QStringLiteral("%1_%2.<UDIM>.%3")
        .arg(request.baseName, mapFileId(map), QString::fromLatin1(extensionOf(request.format)));
}

ExtractMapsDialog::ExtractMapsDialog(std::vector<ExtractObject> objects, std::size_t current, QString folder,
                                     QWidget* parent)
    : QDialog(parent), m_objects(std::move(objects)) {
    setWindowTitle(tr("Extract Texture Maps"));
    setObjectName(QStringLiteral("dialog.extractMaps"));
    QStringList names;
    for (const ExtractObject& object : m_objects) {
        names << object.name;
    }
    const int start = static_cast<int>(std::min(current, m_objects.empty() ? 0 : m_objects.size() - 1));

    auto* content = new QWidget;
    auto* column = new QVBoxLayout(content);

    // Target and source (MUDBOX_PARITY §6).
    auto* models = new QGroupBox(tr("Target and source"), content);
    auto* modelForm = new QFormLayout(models);
    m_target = combo(models, QStringLiteral("extract.target"), names, start);
    m_target->setAccessibleDescription(tr("The low-resolution model whose UVs the maps are written in"));
    modelForm->addRow(tr("&Target model:"), m_target);
    m_targetLevel = whole(models, QStringLiteral("extract.targetLevel"), 0, 0, 0);
    modelForm->addRow(tr("Target level:"), m_targetLevel);
    m_smoothTarget = check(models, QStringLiteral("extract.smoothTarget"), tr("Smooth target mod&el"), true);
    m_smoothTarget->setAccessibleDescription(
        tr("Bake against the target subdivided to the source's level, the surface a renderer displaces"));
    modelForm->addRow(QString(), m_smoothTarget);
    m_smoothUvs = check(models, QStringLiteral("extract.smoothUvs"), tr("Smooth target U&Vs"), true);
    modelForm->addRow(QString(), m_smoothUvs);
    m_sourceKind = combo(models, QStringLiteral("extract.sourceKind"),
                         {tr("Same model, higher level"), tr("Another model")});
    modelForm->addRow(tr("&Source:"), m_sourceKind);
    m_source = combo(models, QStringLiteral("extract.source"), names, start);
    modelForm->addRow(tr("Source model:"), m_source);
    m_sourceLevel = whole(models, QStringLiteral("extract.sourceLevel"), 1, 1, 1);
    modelForm->addRow(tr("Source level:"), m_sourceLevel);
    column->addWidget(models);

    // §6 Method: how a texel finds the source surface (ADR-016).
    auto* method = new QGroupBox(tr("Method"), content);
    auto* methodForm = new QFormLayout(method);
    m_method = combo(method, QStringLiteral("extract.method"), {tr("Subdivision"), tr("Ray casting")});
    m_method->setAccessibleDescription(
        tr("Subdivision follows the levels exactly; ray casting searches along "
           "the normal and works between different models"));
    methodForm->addRow(tr("Met&hod:"), m_method);
    m_bestGuess = check(method, QStringLiteral("extract.bestGuess"), tr("Best &guess"), true);
    methodForm->addRow(QString(), m_bestGuess);
    m_searchDistance = length(method, QStringLiteral("extract.searchDistance"), 0.0, 1.0e6, 0.1, 4);
    methodForm->addRow(tr("Sea&rch distance:"), m_searchDistance);
    m_choice = combo(method, QStringLiteral("extract.choice"),
                     {tr("Closest"), tr("Furthest outside"), tr("Furthest inside")});
    methodForm->addRow(tr("Hit to &keep:"), m_choice);
    column->addWidget(method);

    // §6 Maps, any number in one job.
    auto* maps = new QGroupBox(tr("Maps"), content);
    auto* mapForm = new QFormLayout(maps);
    m_normal = check(maps, QStringLiteral("extract.normal"), tr("&Normal map"), true);
    m_normalSpace =
        combo(maps, QStringLiteral("extract.normalSpace"), {tr("Tangent space"), tr("Object space")});
    m_normalSpace->setAccessibleName(tr("Normal map space"));
    mapForm->addRow(m_normal, m_normalSpace);
    m_flipGreen = check(maps, QStringLiteral("extract.flipGreen"), tr("Flip green (Y), DirectX"), false);
    m_flipRed = check(maps, QStringLiteral("extract.flipRed"), tr("Flip red (X)"), false);
    auto* flips = new QHBoxLayout;
    flips->addWidget(m_flipGreen);
    flips->addWidget(m_flipRed);
    mapForm->addRow(QString(), flips);
    m_displacement = check(maps, QStringLiteral("extract.displacement"), tr("&Displacement map"), false);
    m_normalise = check(maps, QStringLiteral("extract.normalise"), tr("Normalise to 0-1"), false);
    mapForm->addRow(m_displacement, m_normalise);
    m_midpoint = number(maps, QStringLiteral("extract.midpoint"), -1000.0, 1000.0, 0.0, 4);
    mapForm->addRow(tr("Displacement midpoint:"), m_midpoint);
    m_scale = number(maps, QStringLiteral("extract.scale"), -1.0e6, 1.0e6, 1.0, 4);
    mapForm->addRow(tr("Displacement scale:"), m_scale);
    m_vector = check(maps, QStringLiteral("extract.vector"), tr("Vector displace&ment map"), false);
    m_vectorSpace = combo(maps, QStringLiteral("extract.vectorSpace"),
                          {tr("Absolute tangent"), tr("Tangent (relative)"), tr("Object"), tr("World")});
    m_vectorSpace->setAccessibleName(tr("Vector displacement space"));
    mapForm->addRow(m_vector, m_vectorSpace);
    m_ambient = check(maps, QStringLiteral("extract.ambient"), tr("&Ambient occlusion"), false);
    m_ambientRays = whole(maps, QStringLiteral("extract.ambientRays"), 4, 1024, 64);
    m_ambientRays->setAccessibleName(tr("Ambient occlusion rays"));
    mapForm->addRow(m_ambient, m_ambientRays);
    m_ambientDistance = length(maps, QStringLiteral("extract.ambientDistance"), 0.0, 1.0e6, 0.0, 4);
    m_ambientDistance->setSpecialValueText(tr("Automatic"));
    mapForm->addRow(tr("Occlusion distance:"), m_ambientDistance);
    m_cavity = check(maps, QStringLiteral("extract.cavity"), tr("&Cavity"), false);
    m_cavityRays = whole(maps, QStringLiteral("extract.cavityRays"), 4, 1024, 64);
    m_cavityRays->setAccessibleName(tr("Cavity rays"));
    mapForm->addRow(m_cavity, m_cavityRays);
    m_cavityDistance = length(maps, QStringLiteral("extract.cavityDistance"), 0.0, 1.0e6, 0.0, 4);
    m_cavityDistance->setSpecialValueText(tr("Automatic"));
    mapForm->addRow(tr("Cavity reach:"), m_cavityDistance);
    column->addWidget(maps);

    // §6 Output.
    auto* output = new QGroupBox(tr("Output"), content);
    auto* outputForm = new QFormLayout(output);
    m_size = combo(output, QStringLiteral("extract.size"),
                   {QStringLiteral("512"), QStringLiteral("1024"), QStringLiteral("2048"),
                    QStringLiteral("4096"), QStringLiteral("8192")},
                   2);
    outputForm->addRow(tr("Image si&ze (per UDIM tile):"), m_size);
    m_antialiasing = combo(output, QStringLiteral("extract.antialiasing"),
                           {tr("1x (off)"), tr("2x (4 samples)"), tr("4x (16 samples)")});
    outputForm->addRow(tr("Antia&liasing:"), m_antialiasing);
    m_padding = whole(output, QStringLiteral("extract.padding"), 0, 64, 2);
    m_padding->setSuffix(tr(" texels"));
    outputForm->addRow(tr("Edge padd&ing:"), m_padding);
    m_udims = new QLineEdit(output);
    m_udims->setObjectName(QStringLiteral("extract.udims"));
    m_udims->setPlaceholderText(tr("Every tile the UVs use"));
    m_udims->setAccessibleDescription(tr("UDIM tile numbers separated by commas, or empty for every tile"));
    outputForm->addRow(tr("&UDIM tiles:"), m_udims);
    m_depth =
        combo(output, QStringLiteral("extract.depth"), {tr("8-bit"), tr("16-bit"), tr("32-bit float")}, 2);
    outputForm->addRow(tr("Bit de&pth:"), m_depth);
    m_format = combo(
        output, QStringLiteral("extract.format"),
        {QStringLiteral("OpenEXR (.exr)"), QStringLiteral("TIFF (.tif)"), QStringLiteral("PNG (.png)")});
    outputForm->addRow(tr("&Format:"), m_format);
    m_folder = new QLineEdit(std::move(folder), output);
    m_folder->setObjectName(QStringLiteral("extract.folder"));
    auto* browse = new QPushButton(tr("Bro&wse…"), output);
    browse->setObjectName(QStringLiteral("extract.browse"));
    browse->setAccessibleName(tr("Browse for the output folder"));
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(m_folder, 1);
    folderRow->addWidget(browse);
    auto* folderLabel = new QLabel(tr("&Output folder:"), output);
    folderLabel->setBuddy(m_folder);
    outputForm->addRow(folderLabel, folderRow);
    m_baseName = new QLineEdit(output);
    m_baseName->setObjectName(QStringLiteral("extract.baseName"));
    outputForm->addRow(tr("&Base name:"), m_baseName);
    m_names = new QLabel(output);
    m_names->setObjectName(QStringLiteral("extract.names"));
    m_names->setWordWrap(true);
    m_names->setAccessibleName(tr("Files written"));
    makeKeyboardReadable(m_names);
    outputForm->addRow(tr("Files:"), m_names);
    m_applyToMaterial = check(output, QStringLiteral("extract.applyToMaterial"),
                              tr("Appl&y the normal map to the material"), true);
    outputForm->addRow(QString(), m_applyToMaterial);
    column->addWidget(output);

    auto* scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // the settings fit the width
    keepFocusInView(scroll);

    m_problem = new QLabel(this);
    m_problem->setObjectName(QStringLiteral("extract.problem"));
    m_problem->setWordWrap(true);
    m_problem->setAccessibleName(tr("Why the maps cannot be extracted"));
    makeKeyboardReadable(m_problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_extract = buttons->button(QDialogButtonBox::Ok);
    m_extract->setText(tr("E&xtract"));
    connect(buttons, &QDialogButtonBox::accepted, this, &ExtractMapsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(scroll, 1);
    layout->addWidget(m_problem);
    layout->addWidget(buttons);
    // The settings scroll; the frame must fit 1280×720 logical pixels (1920×1080 at
    // 150 %, dialog_fit_checks.h), title bar included.
    resize(560, 620);

    if (start < static_cast<int>(m_objects.size())) {
        m_baseName->setText(m_objects[static_cast<std::size_t>(start)].name);
        m_targetLevel->setRange(0, static_cast<int>(m_objects[static_cast<std::size_t>(start)].levels) - 1);
    }
    connect(browse, &QPushButton::clicked, this, &ExtractMapsDialog::browse);
    for (QComboBox* box :
         {m_target, m_sourceKind, m_source, m_method, m_normalSpace, m_vectorSpace, m_depth, m_format}) {
        connect(box, &QComboBox::currentIndexChanged, this, &ExtractMapsDialog::syncControls);
    }
    for (QCheckBox* box :
         {m_bestGuess, m_normal, m_displacement, m_normalise, m_vector, m_ambient, m_cavity}) {
        connect(box, &QCheckBox::toggled, this, &ExtractMapsDialog::syncControls);
    }
    for (QSpinBox* spin : {m_targetLevel, m_sourceLevel}) {
        connect(spin, &QSpinBox::valueChanged, this, &ExtractMapsDialog::syncControls);
    }
    connect(m_baseName, &QLineEdit::textChanged, this, &ExtractMapsDialog::syncControls);
    connect(m_folder, &QLineEdit::textChanged, this, &ExtractMapsDialog::syncControls);
    connect(m_udims, &QLineEdit::textChanged, this, &ExtractMapsDialog::syncControls);
    if (!m_objects.empty()) {
        // The highest level of the current object is the usual source.
        m_sourceLevel->setRange(
            1, std::max(1, static_cast<int>(m_objects[static_cast<std::size_t>(start)].levels) - 1));
        m_sourceLevel->setValue(m_sourceLevel->maximum());
    }
    syncControls();
    m_target->setFocus();
}

void ExtractMapsDialog::syncControls() {
    if (m_objects.empty()) {
        m_problem->setText(problem());
        return;
    }
    const auto target = static_cast<std::size_t>(std::max(0, m_target->currentIndex()));
    m_targetLevel->setMaximum(static_cast<int>(m_objects[target].levels) - 1);
    const bool other = m_sourceKind->currentIndex() == 1;
    m_source->setEnabled(other);
    m_sourceLevel->setEnabled(!other);
    if (!other) {
        m_sourceLevel->setRange(
            m_targetLevel->value() + 1,
            std::max(m_targetLevel->value() + 1, static_cast<int>(m_objects[target].levels) - 1));
    }
    m_searchDistance->setEnabled(!m_bestGuess->isChecked());
    m_normalSpace->setEnabled(m_normal->isChecked());
    m_flipGreen->setEnabled(m_normal->isChecked());
    m_flipRed->setEnabled(m_normal->isChecked());
    m_normalise->setEnabled(m_displacement->isChecked());
    m_midpoint->setEnabled(m_displacement->isChecked() && !m_normalise->isChecked());
    m_scale->setEnabled(m_displacement->isChecked() && !m_normalise->isChecked());
    m_vectorSpace->setEnabled(m_vector->isChecked());
    m_ambientRays->setEnabled(m_ambient->isChecked());
    m_ambientDistance->setEnabled(m_ambient->isChecked());
    m_cavityRays->setEnabled(m_cavity->isChecked());
    m_cavityDistance->setEnabled(m_cavity->isChecked());
    m_applyToMaterial->setEnabled(m_normal->isChecked());

    const ExtractRequest current = request();
    QStringList files;
    for (const bake::MapRequest& map : current.settings.maps) {
        files << mapFileName(current, map);
    }
    m_names->setText(files.isEmpty() ? tr("(none)") : breakable(files.join(QStringLiteral("\n"))));
    m_problem->setText(problem());
    m_extract->setEnabled(m_objects[target].hasUvs);
}

ExtractRequest ExtractMapsDialog::request() const {
    ExtractRequest out;
    out.targetObject = static_cast<std::size_t>(std::max(0, m_target->currentIndex()));
    out.targetLevel = static_cast<std::size_t>(m_targetLevel->value());
    out.sourceIsOtherObject = m_sourceKind->currentIndex() == 1;
    out.sourceObject = out.sourceIsOtherObject
                           ? static_cast<std::size_t>(std::max(0, m_source->currentIndex()))
                           : out.targetObject;
    out.sourceLevel = out.sourceIsOtherObject && out.sourceObject < m_objects.size()
                          ? m_objects[out.sourceObject].activeLevel
                          : static_cast<std::size_t>(m_sourceLevel->value());
    bake::BakeSettings& s = out.settings;
    s.method = m_method->currentIndex() == 0 ? bake::Method::Subdivision : bake::Method::RayCasting;
    s.smoothTarget = m_smoothTarget->isChecked();
    s.smoothTargetUVs = m_smoothUvs->isChecked();
    s.searchDistance = m_bestGuess->isChecked() ? 0.0f : static_cast<float>(m_searchDistance->length());
    s.choice = static_cast<bake::SampleChoice>(m_choice->currentIndex());
    s.width = s.height = m_size->currentText().toUInt();
    s.supersampling =
        std::array<uint32_t, 3>{1, 2, 4}[static_cast<std::size_t>(m_antialiasing->currentIndex())];
    s.padding = static_cast<uint32_t>(m_padding->value());
    s.udims = parseUdims(m_udims->text()).value_or(std::vector<uint32_t>{});
    if (m_normal->isChecked()) {
        bake::MapRequest map;
        map.kind =
            m_normalSpace->currentIndex() == 0 ? bake::MapKind::TangentNormal : bake::MapKind::ObjectNormal;
        map.green = m_flipGreen->isChecked() ? bake::GreenChannel::DirectX : bake::GreenChannel::OpenGL;
        map.flipRed = m_flipRed->isChecked();
        s.maps.push_back(map);
    }
    if (m_displacement->isChecked()) {
        bake::MapRequest map;
        map.kind = bake::MapKind::Displacement;
        map.normalise = m_normalise->isChecked();
        map.midpoint = static_cast<float>(m_midpoint->value());
        map.scale = static_cast<float>(m_scale->value());
        s.maps.push_back(map);
    }
    if (m_vector->isChecked()) {
        bake::MapRequest map;
        map.kind = bake::MapKind::VectorDisplacement;
        map.vectorSpace = static_cast<bake::VectorSpace>(m_vectorSpace->currentIndex());
        s.maps.push_back(map);
    }
    if (m_ambient->isChecked()) {
        bake::MapRequest map;
        map.kind = bake::MapKind::AmbientOcclusion;
        map.rays = static_cast<uint32_t>(m_ambientRays->value());
        map.distance = static_cast<float>(m_ambientDistance->length());
        s.maps.push_back(map);
    }
    if (m_cavity->isChecked()) {
        bake::MapRequest map;
        map.kind = bake::MapKind::Cavity;
        map.rays = static_cast<uint32_t>(m_cavityRays->value());
        map.distance = static_cast<float>(m_cavityDistance->length());
        s.maps.push_back(map);
    }
    out.depth = static_cast<MapDepth>(m_depth->currentIndex());
    out.format = static_cast<MapFormat>(m_format->currentIndex());
    out.folder = typedPath(m_folder->text());
    out.baseName = m_baseName->text().trimmed();
    out.applyNormalToMaterial = m_applyToMaterial->isChecked() && m_normal->isChecked();
    return out;
}

QString ExtractMapsDialog::problem() const {
    if (m_objects.empty()) {
        return tr("The scene has no model to extract maps from.");
    }
    const ExtractRequest r = request();
    if (r.settings.maps.empty()) {
        return tr("Choose at least one map.");
    }
    if (!m_objects[r.targetObject].hasUvs) {
        return tr("%1 has no UVs, which the maps need. Run Mesh > UV > Auto UV first, then extract.")
            .arg(m_objects[r.targetObject].name);
    }
    if (!r.sourceIsOtherObject && r.sourceLevel <= r.targetLevel) {
        return tr("The source level must be above the target level: add a level (Shift+D) or choose another "
                  "model as the source.");
    }
    if (r.format == MapFormat::Png && r.depth == MapDepth::Bits32) {
        return tr("PNG holds 8 or 16 bits: choose OpenEXR or TIFF for 32-bit maps.");
    }
    if (r.format == MapFormat::Exr && r.depth == MapDepth::Bits8) {
        return tr("OpenEXR holds 16-bit or 32-bit floats: choose 16 or 32 bits, or TIFF or PNG for 8 bits.");
    }
    if (!parseUdims(m_udims->text())) {
        return tr("UDIM tiles: list numbers from 1001 to 9999, or leave the field empty for every tile.");
    }
    if (r.folder.isEmpty()) {
        return tr("Choose an output folder.");
    }
    if (r.baseName.isEmpty()) {
        return tr("Give the files a base name.");
    }
    // The base name is joined to the folder: path characters would put the maps somewhere
    // else, or fail after the whole bake (audit 2026-11-25 M6).
    static const QRegularExpression pathCharacters(QStringLiteral(R"([/\\:*?"<>|])"));
    if (r.baseName.contains(pathCharacters) || r.baseName.startsWith(QLatin1Char('.'))) {
        return tr("The base name cannot start with a dot or contain / \\ : * ? \" < > |");
    }
    return {};
}

void ExtractMapsDialog::accept() {
    const QString why = problem();
    m_problem->setText(why);
    if (why.isEmpty()) {
        QDialog::accept();
    } else {
        m_problem->setFocus(); // read out by screen readers; Tab goes on to the buttons
    }
}

void ExtractMapsDialog::browse() {
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Output Folder"), m_folder->text());
    if (!folder.isEmpty()) {
        m_folder->setText(folder);
    }
}

} // namespace cumadh::app
