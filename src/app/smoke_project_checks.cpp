#include "app/smoke_project_checks.h"

#include "app/displacement_import_dialog.h"
#include "app/qt_paths.h"
#include "core/image/image.h"
#include "io/image/image_io.h"

#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QMessageBox>

#include <optional>
#include <string>

namespace cre::app {
namespace {

// A small linear float EXR of `channels` channels, all 0.5; empty on success.
QString writeMap(const QString& path, int channels) {
    std::string error;
    std::optional<Image> image = Image::create(8, 8, channels, PixelType::Float32, error);
    if (!image) {
        return QString::fromStdString(error);
    }
    for (float& sample : *image->floatSamples()) {
        sample = 0.5f;
    }
    return QString::fromStdString(io::writeImage(toPath(path), *image));
}

} // namespace

QString closeOpenFailureBox(QWidget* window, const QString& plainWords) {
    auto* box = window->findChild<QMessageBox*>(QStringLiteral("project.openFailed"));
    if (box == nullptr || !box->isVisible()) {
        return QStringLiteral("no \"Could not open project\" box was shown");
    }
    QString problem;
    if (box->windowTitle() != QStringLiteral("Could not open project")) {
        problem = QStringLiteral("the box is titled \"%1\"").arg(box->windowTitle());
    } else if (!box->informativeText().contains(plainWords)) {
        problem = QStringLiteral("the box does not say \"%1\": %2").arg(plainWords, box->informativeText());
    } else if (box->detailedText().isEmpty()) {
        problem = QStringLiteral("the box has no details");
    }
    box->close(); // deletes it (WA_DeleteOnClose)
    return problem;
}

QString checkDisplacementTypeGuess(QWidget* parent, const QString& folder) {
    // Names Extract Texture Maps does not give, so only the channels can tell.
    const QString scalar = QDir(folder).filePath(QStringLiteral("height_map.exr"));
    const QString vector = QDir(folder).filePath(QStringLiteral("detail_map.exr"));
    for (const auto& [path, channels] : {std::pair{scalar, 1}, std::pair{vector, 3}}) {
        if (const QString error = writeMap(path, channels); !error.isEmpty()) {
            return QStringLiteral("cannot write a test map: %1").arg(error);
        }
    }
    DisplacementImportDialog dialog(QStringLiteral("grid"), 3, 2, folder, parent);
    dialog.show();
    dialog.setPath(vector);
    if (dialog.request().settings.kind != bake::DisplacementKind::Vector ||
        dialog.request().settings.space != bake::VectorSpace::AbsoluteTangent) {
        return QStringLiteral("a three-channel map did not choose vector displacement, absolute tangent");
    }
    dialog.setPath(scalar);
    if (dialog.request().settings.kind != bake::DisplacementKind::Scalar) {
        return QStringLiteral("a one-channel map did not choose Displacement (along the normal)");
    }
    // A vector type for it: Import is refused, in the dialog, which stays open.
    dialog.findChild<QComboBox*>()->setCurrentIndex(1);
    dialog.accept();
    const auto* problem = dialog.findChild<QLabel*>(QStringLiteral("importDisplacement.problem"));
    if (dialog.result() == QDialog::Accepted || !dialog.isVisible() || problem == nullptr ||
        !problem->isVisible() || !problem->text().contains(QStringLiteral("1 channel"))) {
        return QStringLiteral("a vector type for a one-channel map was not refused inside the open dialog "
                              "(it says \"%1\")")
            .arg(problem != nullptr ? problem->text() : QString());
    }
    dialog.reject();
    return {};
}

DisplacementImportDialog* openDisplacementDialog(QWidget* window) {
    auto* dialog = window->findChild<DisplacementImportDialog*>();
    return dialog != nullptr && dialog->isVisible() ? dialog : nullptr;
}

} // namespace cre::app
