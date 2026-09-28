# cre_gpu: the thin Vulkan 1.3 RHI (ARCHITECTURE §6). Qt-free. It links only the
# Vulkan headers and VMA, never the Vulkan loader: function pointers are fetched at run
# time from the vkGetInstanceProcAddr the application provides (see vulkan_functions.h).
add_library(cre_gpu STATIC
  barrier.h
  barrier.cpp
  device.h
  device.cpp
  device_surface.cpp
  pipeline.h
  pipeline.cpp
  resources.h
  swapchain.h
  swapchain.cpp
  timestamps.h
  timestamps.cpp
  vma.cpp
  vulkan_functions.h
  vulkan_functions.cpp)

target_link_libraries(cre_gpu
  PUBLIC Vulkan::Headers
  PRIVATE cre_core GPUOpen::VulkanMemoryAllocator)
# No prototypes: calling a Vulkan function directly (instead of through the loaded
# tables) is a compile error. VMA loads its own functions dynamically.
target_compile_definitions(cre_gpu PRIVATE
  VK_NO_PROTOTYPES
  VMA_STATIC_VULKAN_FUNCTIONS=0
  VMA_DYNAMIC_VULKAN_FUNCTIONS=1)
cre_set_warnings(cre_gpu)
