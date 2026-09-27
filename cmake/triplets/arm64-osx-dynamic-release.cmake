# arm64-osx-dynamic, release libraries only. Used by macOS CI, which must build qtbase
# with Vulkan through vcpkg (the official prebuilt macOS Qt has no Vulkan support) and
# cannot afford to build Qt twice. Cré's Debug build links these release libraries,
# which is fine on macOS (one C++ runtime for both configurations).
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)

set(VCPKG_BUILD_TYPE release)
