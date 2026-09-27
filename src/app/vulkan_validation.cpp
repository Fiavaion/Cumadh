#include "app/vulkan_validation.h"

#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <atomic>
#include <cstring>

namespace cre::app {
namespace {

std::atomic<int> g_validationErrors{0}; // the layer may call back from any thread

// Errors caused by Qt's own code, not Cré's, logged as warnings instead of counted.
// VUID-vkQueueSubmit-pSignalSemaphores-00067: QVulkanWindow (Qt 6.10, 6.11) signals one
// "render finished" semaphore per frame in flight rather than per swapchain image, so
// the layer sees it signalled while the presentation engine may still hold it.
// LESSON-BUG-002.
bool isKnownQtIssue(const char* messageId) {
    return std::strcmp(messageId, "VUID-vkQueueSubmit-pSignalSemaphores-00067") == 0;
}

} // namespace

void installValidationErrorCounter(QVulkanInstance& instance) {
    instance.installDebugOutputFilter([](QVulkanInstance::DebugMessageSeverityFlags severity,
                                         QVulkanInstance::DebugMessageTypeFlags, const void* message) {
        const auto* data = static_cast<const VkDebugUtilsMessengerCallbackDataEXT*>(message);
        const char* text = data != nullptr && data->pMessage != nullptr ? data->pMessage : "(no text)";
        const char* id = data != nullptr && data->pMessageIdName != nullptr ? data->pMessageIdName : "";
        if (severity.testFlag(QVulkanInstance::ErrorSeverity) && !isKnownQtIssue(id)) {
            ++g_validationErrors;
            spdlog::error("Vulkan validation [{}]: {}", id, text);
        } else if (severity.testFlag(QVulkanInstance::ErrorSeverity)) {
            spdlog::warn("Vulkan validation, known Qt issue [{}]: {}", id, text);
        } else if (severity.testFlag(QVulkanInstance::WarningSeverity)) {
            spdlog::warn("Vulkan validation [{}]: {}", id, text);
        }
        return true; // logged here; Qt need not print it again
    });
}

int validationErrorCount() { return g_validationErrors.load(); }

} // namespace cre::app
