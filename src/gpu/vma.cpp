// The one translation unit that compiles the Vulkan Memory Allocator's implementation.
// VMA is configured (in CMakeLists.txt) to fetch Vulkan functions at run time through
// vkGetInstanceProcAddr / vkGetDeviceProcAddr, because Cumadh does not link the loader.

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
