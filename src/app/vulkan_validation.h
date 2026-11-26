#pragma once

// Vulkan validation-layer error counting, so `cumadh --smoke` can fail on them.
//
// Debug builds enable VK_LAYER_KHRONOS_validation when it is installed (main.cpp). The
// filter installed here logs the layer's warnings and errors and counts the errors.

class QVulkanInstance;

namespace cumadh::app {

// Call before instance.create().
void installValidationErrorCounter(QVulkanInstance& instance);

// Validation errors reported so far in this process.
int validationErrorCount();

} // namespace cumadh::app
