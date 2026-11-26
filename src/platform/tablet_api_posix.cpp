// macOS and Linux: Qt always uses the system's tablet API (NSEvent on macOS; XInput2 or
// the Wayland tablet protocol on Linux), so there is nothing to choose.

#include "platform/tablet_api.h"

namespace cumadh::platform {

bool tabletApiSelectable() { return false; }

TabletApi setTabletApi(TabletApi) { return TabletApi::SystemDefault; }

TabletApi activeTabletApi() { return TabletApi::SystemDefault; }

} // namespace cumadh::platform
