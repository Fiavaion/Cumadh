#pragma once

// Checks `cre --smoke-project` (smoke_project.h) runs on the file dialogs and messages of
// the project and import commands (QA pass 2026-10).

#include <QString>

class QWidget;

namespace cre::app {

class DisplacementImportDialog;

// The "Could not open project" box a failed open shows (ProjectController's
// showOpenFailure): it must be shown, say `plainWords`, carry the technical reason under
// Details, and is closed here so it does not stay over later steps. Returns a failure or
// an empty string.
QString closeOpenFailureBox(QWidget* window, const QString& plainWords);

// Import Displacement Map as Layer (displacement_import_dialog.h): the dialog defaulted to
// a vector type whatever the file, and Cré's own one-channel map then failed. Writes a
// one-channel and a three-channel EXR into `folder` and checks that each file chosen sets
// the matching type (Displacement; vector, absolute tangent), and that Import with a
// vector type for the one-channel map is refused inside the still-open dialog; a typed or
// pasted path detects the same, also in the quotes "Copy as path" adds, and Enter in the
// path field does not import. Returns a failure or an empty string.
QString checkDisplacementTypeGuess(QWidget* parent, const QString& folder);

// The shown Import Displacement Map dialog of `window` (the controller's), or nullptr.
DisplacementImportDialog* openDisplacementDialog(QWidget* window);

} // namespace cre::app
