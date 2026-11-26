#include "app/dialog_fit_checks.h"

#include "app/auto_uv_dialog.h"
#include "app/channel_setup_dialog.h"
#include "app/displacement_import_dialog.h"
#include "app/export_controller.h"
#include "app/extract_maps_dialog.h"
#include "app/help/help_browser.h"
#include "app/hotkeys.h"
#include "app/import_options_dialog.h"
#include "app/main_window.h"
#include "app/preferences/preferences_dialog.h"
#include "app/preferences/shortcut_capture_dialog.h"
#include "app/recovery_dialog.h"
#include "app/remesh_dialog.h"
#include "core/input/navigation_scheme.h"

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QPixmap>
#include <QTimer>

#include <memory>

namespace cumadh::app {
namespace {

constexpr int kModalWaitMs = 400; // a modal dialog is measured this long after its command

// Where the measurements go.
struct Fit {
    QString outputDirectory; // with a path, each dialog is also saved as dialog_<name>.png
    QStringList& notes;
    QStringList& failures;
};

// "<name> is WxH" for the log, and a failure when it is larger than the smallest screen.
void measure(QWidget* dialog, const QString& name, Fit& fit) {
    const QSize frame = dialog->frameGeometry().size();
    if (!fit.outputDirectory.isEmpty()) {
        QString file = name.toLower();
        file.replace(QLatin1Char(' '), QLatin1Char('_'));
        dialog->grab().save(QDir(fit.outputDirectory).filePath(QStringLiteral("dialog_%1.png").arg(file)));
    }
    fit.notes << QStringLiteral("%1 is %2x%3").arg(name).arg(frame.width()).arg(frame.height());
    if (frame.width() > kSmallestScreen.width() || frame.height() > kSmallestScreen.height()) {
        fit.failures << QStringLiteral("%1 is %2x%3 logical pixels, larger than a %4x%5 screen (1920x1080 at "
                                       "150 %)")
                            .arg(name)
                            .arg(frame.width())
                            .arg(frame.height())
                            .arg(kSmallestScreen.width())
                            .arg(kSmallestScreen.height());
    }
}

void measureShown(QWidget* dialog, const QString& name, Fit& fit) {
    dialog->show();
    QCoreApplication::processEvents();
    measure(dialog, name, fit);
    dialog->hide();
}

// Triggers `actionName`, whose command runs a dialog modally, and measures that dialog
// from a timer inside its event loop before cancelling it.
void measureModal(MainWindow* window, const char* actionName, const QString& name, Fit& fit) {
    QAction* action = window->findChild<QAction*>(QLatin1String(actionName));
    if (action == nullptr) {
        fit.failures << QStringLiteral("no command %1 to open %2").arg(QLatin1String(actionName), name);
        return;
    }
    // Shared with the timer, which may fire after this function returns if the command
    // opened nothing.
    struct Seen {
        bool opened = false;
        QStringList notes, failures;
    };
    auto seen = std::make_shared<Seen>();
    QTimer::singleShot(kModalWaitMs, [seen, name, folder = fit.outputDirectory] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        seen->opened = true;
        Fit inner{folder, seen->notes, seen->failures};
        measure(dialog, name, inner);
        dialog->reject();
    });
    action->trigger();
    if (!seen->opened) { // let the timer pass, so it never answers a later dialog
        QEventLoop loop;
        QTimer::singleShot(kModalWaitMs * 2, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (!seen->opened) {
        fit.failures << QStringLiteral("%1 did not open from %2").arg(name, QLatin1String(actionName));
    }
    fit.notes << seen->notes;
    fit.failures << seen->failures;
}

} // namespace

void checkDialogsFit(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                     QStringList& failures) {
    Fit fit{outputDirectory, notes, failures};
    const QString folder = QDir::tempPath();
    const QString name = QStringLiteral("a_model_with_a_long_name_from_a_student_scene");
    {
        // No UVs: the dialog then also shows why it cannot extract.
        ExtractMapsDialog dialog({{name, 4, 3, false}, {QStringLiteral("other"), 2, 1, true}}, 0, folder,
                                 window);
        measureShown(&dialog, QStringLiteral("Extract Texture Maps"), fit);
    }
    {
        ExportDialog dialog(QDir(folder).filePath(name + QStringLiteral(".fbx")), 4, window);
        measureShown(&dialog, QStringLiteral("Export"), fit);
    }
    {
        DisplacementImportDialog dialog(name, 4, 3, folder, window);
        measureShown(&dialog, QStringLiteral("Import Displacement Map as Layer"), fit);
    }
    {
        RemeshObject object;
        object.name = name;
        object.levels = 4;
        object.activeLevel = 3;
        object.frozen = true;
        object.guideCurves = 3;
        object.levelTriangles = {12'000, 48'000, 192'000, 768'000}; // the estimate's line shown
        object.levelSourceBytes = {1u << 20, 4u << 20, 16u << 20, 64u << 20};
        RemeshDialog dialog({object}, 0, uint64_t{8} << 30, window);
        measureShown(&dialog, QStringLiteral("Remesh"), fit);
    }
    {
        AutoUvDialog dialog(name, uv::UnwrapOptions{},
                            QStringLiteral("Painted seams and protected areas guide the unwrap."), window);
        measureShown(&dialog, QStringLiteral("Auto UV"), fit);
    }
    {
        ChannelSetupDialog dialog(paint::PaintChannel::Diffuse, name, {1001, 1002, 1011, 1012}, window);
        measureShown(&dialog, QStringLiteral("Set Up Channel"), fit);
    }
    {
        ImportOptionsDialog dialog(name + QStringLiteral(".fbx"), false, window);
        measureShown(&dialog, QStringLiteral("Import options"), fit);
    }
    {
        PreferencesDialog dialog(window->hotkeys()->map(), window->hotkeys()->actions(),
                                 NavigationPreferences{}, input::builtinSchemes(),
                                 platform::TabletApi::WindowsInk, AutosavePreferences{}, DisplayPreferences{},
                                 window);
        measureShown(&dialog, QStringLiteral("Preferences"), fit);
    }
    {
        RecoveryCandidate candidate;
        candidate.folder = folder;
        candidate.file = QDir(folder).filePath(QStringLiteral("autosave-1.cumadh"));
        candidate.files = {candidate.file};
        candidate.name = name;
        candidate.when = QDateTime::currentDateTime();
        RecoveryDialog dialog({candidate, candidate}, window);
        measureShown(&dialog, QStringLiteral("Recover Unsaved Work"), fit);
    }
    {
        ShortcutCaptureDialog dialog(window, QStringLiteral("Freeze by Curvature"));
        measureShown(&dialog, QStringLiteral("Assign Hotkey"), fit);
    }
    {
        HelpBrowser browser(QString(), window);
        measureShown(&browser, QStringLiteral("User Guide"), fit);
    }
    measureModal(window, "freeze.byCurvature", QStringLiteral("Freeze by Curvature"), fit);
    measureModal(window, "freeze.overlayOpacity", QStringLiteral("Freeze Overlay Opacity"), fit);
}

} // namespace cumadh::app
