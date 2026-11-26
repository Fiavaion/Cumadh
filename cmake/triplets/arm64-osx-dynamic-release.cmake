# arm64-osx-dynamic, release libraries only. Used by macOS CI, which must build qtbase
# with Vulkan through vcpkg (the official prebuilt macOS Qt has no Vulkan support) and
# cannot afford to build Qt twice. Cumadh's Debug build links these release libraries,
# which is fine on macOS (one C++ runtime for both configurations).
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)

set(VCPKG_BUILD_TYPE release)

# With Vulkan on, Qt's Cocoa platform plugin (Objective-C++) includes
# <MoltenVK/mvk_vulkan.h>. vcpkg has no MoltenVK port, so qtbase takes the header from
# Homebrew (`brew install molten-vk`). Only the header: Qt still loads the Vulkan loader
# at run time and links no MoltenVK library.
#
# qtbase's `network` feature (required by qttools[linguist]) uses res_ninit/res_nclose
# from the system libresolv in QHostInfo, but on the GitHub macOS runner libQt6Network
# was linked without -lresolv ("_res_9_ninit" undefined). Link it explicitly.
if(PORT STREQUAL "qtbase")
  set(VCPKG_CMAKE_CONFIGURE_OPTIONS "-DCMAKE_OBJCXX_FLAGS=-I/opt/homebrew/opt/molten-vk/include")
  set(VCPKG_LINKER_FLAGS "-lresolv")
endif()
