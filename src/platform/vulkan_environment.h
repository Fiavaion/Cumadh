#pragma once

// Settings the Vulkan driver reads from the environment, made before the first Vulkan call
// (ARCHITECTURE ADR-023, M4 review F8).
//
// macOS: MoltenVK compiles shaders with Metal's fast math by default, which may reassociate
// and contract floating-point operations. GPU painting refines its divisions and square
// roots to the CPU's correctly rounded results (Dekker's product, LESSON-PERF-014) and
// relies on every operation rounding as written, so MVK_CONFIG_FAST_MATH_ENABLED is set to 0
// (never), overriding any value the user's environment has. Windows and Linux drivers take
// SPIR-V's rounding as written; nothing is set there.
//
// macOS, installed app: Cumadh.app carries its own Vulkan loader and MoltenVK (ADR-029), and
// QT_VULKAN_LIB is set to the loader's path in the bundle (unless already set), because Qt
// would otherwise look for the loader only in the system's library folders.

namespace cumadh::platform {

// Call once, before the Vulkan instance is created. Returns what it set, for the log
// ("" when nothing).
const char* prepareVulkanEnvironment();

} // namespace cumadh::platform
