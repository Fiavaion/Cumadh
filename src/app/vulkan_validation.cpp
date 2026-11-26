#include "app/vulkan_validation.h"

#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <atomic>

namespace cumadh::app {
namespace {

std::atomic<int> g_validationErrors{0}; // the layer may call back from any thread

} // namespace

void installValidationErrorCounter(QVulkanInstance& instance) {
    instance.installDebugOutputFilter([](QVulkanInstance::DebugMessageSeverityFlags severity,
                                         QVulkanInstance::DebugMessageTypeFlags, const void* message) {
        const auto* data = static_cast<const VkDebugUtilsMessengerCallbackDataEXT*>(message);
        const char* text = data != nullptr && data->pMessage != nullptr ? data->pMessage : "(no text)";
        const char* id = data != nullptr && data->pMessageIdName != nullptr ? data->pMessageIdName : "";
        if (severity.testFlag(QVulkanInstance::ErrorSeverity)) {
            ++g_validationErrors;
            spdlog::error("Vulkan validation [{}]: {}", id, text);
        } else if (severity.testFlag(QVulkanInstance::WarningSeverity)) {
            spdlog::warn("Vulkan validation [{}]: {}", id, text);
        }
        return true; // logged here; Qt need not print it again
    });
}

int validationErrorCount() { return g_validationErrors.load(); }

} // namespace cumadh::app
