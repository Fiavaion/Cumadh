#include "platform/vulkan_environment.h"

#include <mach-o/dyld.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <climits>
#include <cstdint>
#include <string>

namespace cumadh::platform {

namespace {

// <folder of the running executable>/../Frameworks/libvulkan.1.dylib if that file exists, else
// "". In an installed Cumadh.app the executable is Contents/MacOS/cumadh and the Vulkan loader is in
// Contents/Frameworks (cmake/CumadhInstall.cmake, ADR-029); a build tree has none.
std::string bundledVulkanLoader() {
    char path[PATH_MAX];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) != 0) {
        return {};
    }
    char resolved[PATH_MAX];
    if (realpath(path, resolved) == nullptr) {
        return {};
    }
    std::string loader(resolved);
    loader.erase(loader.rfind('/') + 1);
    loader += "../Frameworks/libvulkan.1.dylib";
    struct stat info{};
    return stat(loader.c_str(), &info) == 0 ? loader : std::string();
}

} // namespace

const char* prepareVulkanEnvironment() {
    static std::string set;
    // MoltenVK reads its configuration when the loader first loads it, so this must come
    // before the instance (vulkan_environment.h).
    setenv("MVK_CONFIG_FAST_MATH_ENABLED", "0", 1);
    set = "MVK_CONFIG_FAST_MATH_ENABLED=0";
    // Qt opens the Vulkan loader by its bare name ("vulkan", version 1), which dlopen looks for
    // only in the system's folders, never inside the app bundle: point Qt at the bundled copy.
    // A value the user set is kept (a developer's own loader).
    if (getenv("QT_VULKAN_LIB") == nullptr) {
        if (const std::string loader = bundledVulkanLoader(); !loader.empty()) {
            setenv("QT_VULKAN_LIB", loader.c_str(), 1);
            set += " QT_VULKAN_LIB=" + loader;
        }
    }
    return set.c_str();
}

} // namespace cumadh::platform
