#include "app/smoke_project_checks.h"

#include "app/app_settings.h"
#include "app/displacement_import_dialog.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "core/image/image.h"
#include "io/image/image_io.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>

#include <optional>
#include <string>

namespace cumadh::app {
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
    // Qt drops a message box's title where the platform's guidelines say alerts have none
    // (macOS): ask Qt rather than naming platforms here.
    QMessageBox probe;
    probe.setWindowTitle(QStringLiteral("title"));
    const bool titlesKept = !probe.windowTitle().isEmpty();
    QString problem;
    if (titlesKept && box->windowTitle() != QStringLiteral("Could not open project")) {
        problem = QStringLiteral("the box is titled \"%1\"").arg(box->windowTitle());
    } else if (!box->informativeText().contains(plainWords)) {
        problem = QStringLiteral("the box does not say \"%1\": %2").arg(plainWords, box->informativeText());
    } else if (box->detailedText().isEmpty()) {
        problem = QStringLiteral("the box has no details");
    }
    box->close(); // deletes it (WA_DeleteOnClose)
    return problem;
}

QString checkMissingProject(QWidget* window, ProjectController* project, const QString& folder,
                            const QString& current) {
    const QString missing =
        QFileInfo(QDir(folder).filePath(QStringLiteral("moved away.cumadh"))).absoluteFilePath();
    QStringList recent = project->recentFiles();
    recent.prepend(missing); // as if opened before, then moved
    appSettings().setValue(QStringLiteral("project/recentFiles"), recent);
    bool openedOk = true;
    const QMetaObject::Connection watch =
        QObject::connect(project, &ProjectController::opened, [&openedOk](bool ok) { openedOk = ok; });
    project->open(missing);
    QObject::disconnect(watch);
    auto* box = window->findChild<QMessageBox*>(QStringLiteral("project.missingFile"));
    auto* remove =
        box == nullptr ? nullptr : box->findChild<QPushButton*>(QStringLiteral("project.missingFile.remove"));
    if (openedOk || box == nullptr || !box->isVisible()) {
        return QStringLiteral("opening a missing project showed no \"cannot find\" box");
    }
    if (!box->text().contains(QStringLiteral("cannot find")) ||
        box->text().contains(QStringLiteral("damaged")) ||
        box->informativeText().contains(QStringLiteral("damaged")) || remove == nullptr) {
        return QStringLiteral("the missing-file box says \"%1 %2\" (or offers no Remove from List)")
            .arg(box->text(), box->informativeText());
    }
    remove->click();
    if (project->recentFiles().contains(missing)) {
        return QStringLiteral("Remove from List left the missing file in Open Recent");
    }
    if (QFileInfo(project->currentPath()) != QFileInfo(current)) {
        return QStringLiteral("the refused open changed the scene's file");
    }
    return {};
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

    // A path typed or pasted, not browsed to: the same detection, on Enter or leaving the field
    // and when Import is pressed straight away (QA 2026-10: only Browse detected the type, so a
    // typed one-channel map kept the vector type and Import refused it).
    DisplacementImportDialog typed(QStringLiteral("grid"), 3, 2, folder, parent);
    typed.show();
    auto* path = typed.findChild<QLineEdit*>(QStringLiteral("importDisplacement.path"));
    path->setText(QDir::toNativeSeparators(vector));
    emit path->editingFinished();
    if (typed.request().settings.kind != bake::DisplacementKind::Vector) {
        return QStringLiteral("a typed three-channel map did not choose vector displacement");
    }
    typed.findChild<QComboBox*>()->setCurrentIndex(2); // the user's choice for the same path stays
    emit path->editingFinished();
    if (typed.request().settings.space != bake::VectorSpace::RelativeTangent) {
        return QStringLiteral("leaving the path field again undid the type the user chose");
    }
    path->setText(scalar); // pasted, then Import at once
    typed.accept();
    if (typed.result() != QDialog::Accepted ||
        typed.request().settings.kind != bake::DisplacementKind::Scalar) {
        return QStringLiteral("Import straight after pasting a one-channel map's path did not choose "
                              "Displacement and import (it says \"%1\")")
            .arg(typed.findChild<QLabel*>(QStringLiteral("importDisplacement.problem"))->text());
    }

    // QA 2026-10: a path from Windows 11's "Copy as path" comes in quotes and was refused as
    // "no file". Leaving the field takes the path without its quotes and detects its type.
    const auto samePath = [](const QString& a, const QString& b) {
        return QDir::cleanPath(QDir::fromNativeSeparators(a)) ==
               QDir::cleanPath(QDir::fromNativeSeparators(b));
    };
    DisplacementImportDialog quoted(QStringLiteral("grid"), 3, 2, folder, parent);
    quoted.show();
    auto* field = quoted.findChild<QLineEdit*>(QStringLiteral("importDisplacement.path"));
    field->setText(QStringLiteral(" \"%1\" ").arg(QDir::toNativeSeparators(scalar)));
    // QA 2026-10: Enter in the path field pressed Import at once. It now takes the path and
    // detects its type; the dialog stays open for Import.
    field->setFocus();
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(field, &enter);
    if (!quoted.isVisible() || quoted.result() == QDialog::Accepted) {
        return QStringLiteral("Enter in the map file field imported at once");
    }
    if (!samePath(field->text(), scalar) ||
        quoted.request().settings.kind != bake::DisplacementKind::Scalar) {
        return QStringLiteral("a pasted quoted path left the field \"%1\" and did not choose Displacement")
            .arg(field->text());
    }
    field->setText(QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(scalar))); // Import at once
    quoted.accept();
    if (quoted.result() != QDialog::Accepted || !samePath(quoted.request().path, scalar)) {
        return QStringLiteral("Import of a quoted path was refused (it says \"%1\")")
            .arg(quoted.findChild<QLabel*>(QStringLiteral("importDisplacement.problem"))->text());
    }
    return {};
}

DisplacementImportDialog* openDisplacementDialog(QWidget* window) {
    auto* dialog = window->findChild<DisplacementImportDialog*>();
    return dialog != nullptr && dialog->isVisible() ? dialog : nullptr;
}

} // namespace cumadh::app
