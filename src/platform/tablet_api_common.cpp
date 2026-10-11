// The OS-independent part of tablet_api.h: preference identifiers.

#include "platform/tablet_api.h"

namespace cre::platform {

std::string_view tabletApiId(TabletApi api) {
    switch (api) {
    case TabletApi::WindowsInk: return "ink";
    case TabletApi::Wintab: return "wintab";
    case TabletApi::SystemDefault: break;
    }
    return "system";
}

TabletApi tabletApiFromId(std::string_view id) {
    if (id == "ink") {
        return TabletApi::WindowsInk;
    }
    if (id == "wintab") {
        return TabletApi::Wintab;
    }
    return TabletApi::SystemDefault;
}

} // namespace cre::platform
