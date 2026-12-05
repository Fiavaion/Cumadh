#include "app/remesh_dialog.h"

#include "remesh/remesh.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>

namespace cumadh::app {
namespace {

// Symmetry choices, in the combo box's order: off, then world and local X, Y, Z (ADR-012).
enum SymmetryChoice { Off, WorldX, WorldY, WorldZ, LocalX, LocalY, LocalZ };

constexpr int kMinimumTarget = 100;
constexpr int kMaximumTarget = 2'000'000;

} // namespace

RemeshDialog::RemeshDialog(std::vector<RemeshObject> objects, std::size_t current, uint64_t budgetBytes,
                           QWidget* parent)
    : QDialog(parent), m_objects(std::move(objects)), m_budget(budgetBytes) {
    setWindowTitle(tr("Remesh (Beta)"));
    setObjectName(QStringLiteral("dialog.remesh"));
    auto* column = new QVBoxLayout(this);
    auto* beta = new QLabel(tr("<b>Early beta.</b> Check the new mesh before you sculpt on it: thin parts "
                               "can come out rough. Edit > Undo brings the old mesh back."),
                            this);
    beta->setObjectName(QStringLiteral("remesh.beta"));
    beta->setWordWrap(true);
    column->addWidget(beta);
    auto* form = new QFormLayout;
    column->addLayout(form);

    m_object = new QComboBox(this);
    m_object->setObjectName(QStringLiteral("remesh.object"));
    for (const RemeshObject& object : m_objects) {
        m_object->addItem(object.name);
    }
    m_object->setCurrentIndex(
        static_cast<int>(std::min(current, m_objects.empty() ? 0 : m_objects.size() - 1)));
    form->addRow(tr("&Model:"), m_object);

    m_level = new QSpinBox(this);
    m_level->setObjectName(QStringLiteral("remesh.level"));
    m_level->setAccessibleDescription(
        tr("The level whose surface is remeshed and whose detail the new levels take on"));
    form->addRow(tr("Source &level:"), m_level);

    m_faces = new QSpinBox(this);
    m_faces->setObjectName(QStringLiteral("remesh.faces"));
    m_faces->setRange(kMinimumTarget, kMaximumTarget);
    m_faces->setSingleStep(1000);
    m_faces->setValue(20'000);
    m_faces->setGroupSeparatorShown(true);
    m_faces->setAccessibleDescription(tr("About how many quads the new base mesh has"));
    form->addRow(tr("Target &quads:"), m_faces);
    m_estimate = new QLabel(this);
    m_estimate->setObjectName(QStringLiteral("remesh.estimate"));
    m_estimate->setWordWrap(true);
    form->addRow(QString(), m_estimate);

    m_adaptive = new QCheckBox(tr("&Adaptive density"), this);
    m_adaptive->setObjectName(QStringLiteral("remesh.adaptive"));
    m_adaptive->setAccessibleDescription(
        tr("Smaller quads where the surface curves more, larger where it is flat"));
    m_adaptive->setChecked(remesh::RemeshOptions{}.adaptiveDensity); // on by default (rework R4)
    form->addRow(QString(), m_adaptive);

    m_sharp = new QCheckBox(tr("Preserve s&harp edges"), this);
    m_sharp->setObjectName(QStringLiteral("remesh.sharp"));
    m_sharp->setAccessibleDescription(tr("Creases sharper than 60 degrees become edge loops"));
    form->addRow(QString(), m_sharp);

    m_symmetry = new QComboBox(this);
    m_symmetry->setObjectName(QStringLiteral("remesh.symmetry"));
    m_symmetry->addItems({tr("Off"), tr("World X"), tr("World Y"), tr("World Z"), tr("Local X"),
                          tr("Local Y"), tr("Local Z")});
    m_symmetry->setAccessibleDescription(
        tr("Remesh one half and mirror it, so the new mesh's topology is symmetric about the plane"));
    form->addRow(tr("S&ymmetry:"), m_symmetry);

    m_frozen = new QCheckBox(tr("Keep the &frozen region as a boundary"), this);
    m_frozen->setObjectName(QStringLiteral("remesh.frozen"));
    m_frozen->setAccessibleDescription(
        tr("The border between the frozen and the free part of the surface becomes an edge loop"));
    form->addRow(QString(), m_frozen);

    // Cumadh extension, PRD M5 "Guide curves ... curve density influence" (ADR-026).
    m_guides = new QCheckBox(tr("Follow the &guide curves"), this);
    m_guides->setObjectName(QStringLiteral("remesh.guides"));
    m_guides->setAccessibleDescription(tr(
        "Edge loops of the new mesh follow the curves drawn with Mesh > Guide Curves > Draw Guide Curves"));
    form->addRow(QString(), m_guides);
    m_guideDensity = new QDoubleSpinBox(this);
    m_guideDensity->setObjectName(QStringLiteral("remesh.guideDensity"));
    m_guideDensity->setRange(1.0, static_cast<double>(remesh::RemeshOptions::kMaxGuideDensity));
    m_guideDensity->setSingleStep(0.5);
    m_guideDensity->setDecimals(1);
    m_guideDensity->setSuffix(QStringLiteral(" ×"));
    m_guideDensity->setAccessibleDescription(
        tr("How many times as many quads per area along the guide curves as elsewhere; 1 for the same"));
    form->addRow(tr("Density along &curves:"), m_guideDensity);
    connect(m_guides, &QCheckBox::toggled, m_guideDensity, &QWidget::setEnabled);

    m_levels = new QComboBox(this);
    m_levels->setObjectName(QStringLiteral("remesh.levels"));
    m_levels->addItem(tr("None: the new mesh only"), 0);
    m_levels->addItem(tr("Automatic"), -1);
    for (int k = 1; k <= 6; ++k) {
        m_levels->addItem(QString::number(k), k);
    }
    m_levels->setAccessibleDescription(
        tr("Subdivision levels rebuilt on the new mesh to carry the finer detail. None keeps the new mesh at "
           "the target's quads; automatic takes as many as the detail needs and the memory allows"));
    form->addRow(tr("Levels to &rebuild:"), m_levels);

    auto* note = new QLabel(
        tr("The new mesh replaces the old one; Undo brings the old one back. It takes the source level's "
           "shape, and any levels rebuilt its finer detail, visible sculpt layers included (the layers "
           "themselves are not kept). The freeze "
           "mask is carried over. Paint is removed: the new mesh has no UVs."),
        this);
    note->setObjectName(QStringLiteral("remesh.note"));
    note->setWordWrap(true);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    note->setFocusPolicy(Qt::StrongFocus); // read by screen readers in the tab order
    column->addWidget(note);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Remesh"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    column->addWidget(buttons);

    connect(m_object, &QComboBox::currentIndexChanged, this, &RemeshDialog::objectChanged);
    connect(m_level, &QSpinBox::valueChanged, this, &RemeshDialog::updateTargetCap);
    connect(m_faces, &QSpinBox::valueChanged, this, &RemeshDialog::updateEstimate);
    objectChanged();
}

void RemeshDialog::objectChanged() {
    const int index = m_object->currentIndex();
    if (index < 0 || static_cast<std::size_t>(index) >= m_objects.size()) {
        return;
    }
    const RemeshObject& object = m_objects[static_cast<std::size_t>(index)];
    m_level->setRange(0, static_cast<int>(object.levels) - 1);
    m_level->setValue(static_cast<int>(object.levels) - 1);
    m_frozen->setEnabled(object.frozen);
    if (!object.frozen) {
        m_frozen->setChecked(false);
        m_frozen->setToolTip(tr("The model's highest level has nothing frozen"));
    } else {
        m_frozen->setToolTip(QString());
    }
    const bool guided = object.guideCurves > 0;
    m_guides->setEnabled(guided);
    m_guides->setChecked(guided);
    m_guides->setToolTip(guided ? tr("%n guide curve(s)", nullptr, static_cast<int>(object.guideCurves))
                                : tr("The model has no guide curves"));
    m_guideDensity->setEnabled(guided);
    updateTargetCap();
}

void RemeshDialog::updateTargetCap() {
    const int index = m_object->currentIndex();
    const auto level = static_cast<std::size_t>(std::max(0, m_level->value()));
    m_cap = kMaximumTarget;
    if (m_budget != 0 && index >= 0 && static_cast<std::size_t>(index) < m_objects.size()) {
        const RemeshObject& object = m_objects[static_cast<std::size_t>(index)];
        if (level < object.levelTriangles.size() && level < object.levelSourceBytes.size()) {
            const uint64_t held = object.heldBytes + object.levelSourceBytes[level];
            const uint64_t available = m_budget > held ? m_budget - held : 0;
            m_cap = remesh::largestRemeshTarget(object.levelTriangles[level], available,
                                                remesh::RemeshOptions{}, kMaximumTarget);
        }
    }
    // Not below the box's least target: that one is then refused by the core, and said so.
    m_faces->setMaximum(std::max<int>(kMinimumTarget, static_cast<int>(m_cap)));
    updateEstimate();
}

void RemeshDialog::updateEstimate() {
    const int index = m_object->currentIndex();
    const auto level = static_cast<std::size_t>(std::max(0, m_level->value()));
    const RemeshObject* object = index >= 0 && static_cast<std::size_t>(index) < m_objects.size()
                                     ? &m_objects[static_cast<std::size_t>(index)]
                                     : nullptr;
    if (object == nullptr || level >= object->levelTriangles.size()) {
        m_estimate->clear();
        m_estimate->hide();
        return;
    }
    const QLocale locale;
    const auto amount = [&locale](uint64_t bytes) {
        if (bytes >= 1'000'000'000) {
            return tr("%1 GB").arg(locale.toString(static_cast<double>(bytes) / 1e9, 'f', 1));
        }
        return tr("%1 MB").arg(locale.toString(std::max<qulonglong>(1, (bytes + 500'000) / 1'000'000)));
    };
    remesh::RemeshOptions options;
    options.targetFaces = static_cast<uint32_t>(m_faces->value());
    const QString needed = amount(remesh::estimateRemeshBytes(object->levelTriangles[level], options));
    QString text;
    if (m_budget == 0) {
        text = tr("The remesh needs about %1 of memory.").arg(needed);
    } else if (m_cap == 0) {
        text = tr("The remesh needs about %1 of memory, more than the memory budget leaves beside the model "
                  "and its undo history: it would be refused.")
                   .arg(needed);
    } else {
        //: %1 memory such as "1.2 GB", %2 a number of quads
        text = tr("The remesh needs about %1 of memory; the memory budget allows up to %2 target quads.")
                   .arg(needed, locale.toString(m_cap));
    }
    m_estimate->setText(text);
    m_estimate->show();
    m_faces->setAccessibleDescription(tr("About how many quads the new base mesh has") +
                                      QStringLiteral(". ") + text);
}

RemeshRequest RemeshDialog::request() const {
    RemeshRequest request;
    request.object = static_cast<std::size_t>(std::max(0, m_object->currentIndex()));
    remesh::RemeshOptions& options = request.options;
    options.sourceLevel = static_cast<std::size_t>(m_level->value());
    options.targetFaces = static_cast<uint32_t>(m_faces->value());
    options.adaptiveDensity = m_adaptive->isChecked();
    options.preserveSharpEdges = m_sharp->isChecked();
    options.keepFrozenBoundary = m_frozen->isEnabled() && m_frozen->isChecked();
    if (const int levels = m_levels->currentData().toInt(); levels >= 0) {
        options.levels = static_cast<uint32_t>(levels);
    }
    request.useGuides = m_guides->isEnabled() && m_guides->isChecked();
    options.guideDensity = static_cast<float>(m_guideDensity->value());
    const RemeshObject* object = request.object < m_objects.size() ? &m_objects[request.object] : nullptr;
    switch (m_symmetry->currentIndex()) {
    case WorldX: options.symmetry = remesh::MirrorPlane{0, 0.0f}; break;
    case WorldY: options.symmetry = remesh::MirrorPlane{1, 0.0f}; break;
    case WorldZ: options.symmetry = remesh::MirrorPlane{2, 0.0f}; break;
    case LocalX: options.symmetry = object ? object->localX : remesh::MirrorPlane{0, 0.0f}; break;
    case LocalY: options.symmetry = object ? object->localY : remesh::MirrorPlane{1, 0.0f}; break;
    case LocalZ: options.symmetry = object ? object->localZ : remesh::MirrorPlane{2, 0.0f}; break;
    default: break;
    }
    return request;
}

} // namespace cumadh::app
