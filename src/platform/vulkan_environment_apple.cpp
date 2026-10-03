#include "platform/vulkan_environment.h"

#include <stdlib.h>

namespace cre::platform {

const char* prepareVulkanEnvironment() {
    // MoltenVK reads its configuration when the loader first loads it, so this must come
    // before the instance (vulkan_environment.h).
    setenv("MVK_CONFIG_FAST_MATH_ENABLED", "0", 1);
    return "MVK_CONFIG_FAST_MATH_ENABLED=0";
}

} // namespace cre::platform
