#pragma once

// User-facing, translated descriptions of navigation bindings, e.g. "Alt+Left drag"
// and "Tumble", for the preferences dialog.

#include "core/input/navigation_scheme.h"

#include <QString>

namespace cumadh::app {

QString describeNavAction(input::NavAction action);
QString describeNavInput(const input::NavBinding& binding);

} // namespace cumadh::app
