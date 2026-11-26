# x64-osx-dynamic-package: the libraries of a macOS release package (tools/package_macos.sh,
# ADR-029); its twin is arm64-osx-dynamic-package.cmake (Apple Silicon).
# Release libraries only, as in arm64-osx-dynamic-release.cmake (CI), with two differences:
# - every library is built for the oldest macOS Cumadh supports (VCPKG_OSX_DEPLOYMENT_TARGET, the
#   macos-clang presets' CMAKE_OSX_DEPLOYMENT_TARGET), not for the build machine's own version,
#   so the app starts there (LSMinimumSystemVersion in packaging/macos/Info.plist.in);
# - qtbase looks for the MoltenVK header in both Homebrew prefixes (/opt/homebrew on Apple
#   Silicon, /usr/local on Intel), as either kind of Mac may build either architecture.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES x86_64)
set(VCPKG_OSX_DEPLOYMENT_TARGET 14.0)

set(VCPKG_BUILD_TYPE release)

# With Vulkan on, Qt's Cocoa platform plugin includes <MoltenVK/mvk_vulkan.h> (header only; see
# arm64-osx-dynamic-release.cmake), and libQt6Network needs the system libresolv.
if(PORT STREQUAL "qtbase")
  set(VCPKG_CMAKE_CONFIGURE_OPTIONS
    "-DCMAKE_OBJCXX_FLAGS=-I/opt/homebrew/opt/molten-vk/include -I/usr/local/opt/molten-vk/include")
  set(VCPKG_LINKER_FLAGS "-lresolv")
endif()
