# macOS install rules: `cmake --install` assembles Cumadh.app, a self-contained, ad-hoc signed
# app bundle, the input of tools/package_macos.sh (ADR-029). Included by CumadhInstall.cmake,
# which has already installed cumadh into Contents/MacOS (with its runtime dependency set
# cumadh_runtime_dylibs), the assets into Contents/Resources/assets and the licence texts into
# Contents/Resources/licenses.
#
# The bundle is put together here rather than by building cumadh as a MACOSX_BUNDLE, so the build
# tree and every ctest run on macOS stay exactly as they were. vcpkg's Qt has no macdeployqt
# (qttools is built with Linguist only, as on Windows: LESSON-BUILD-024), so the libraries come
# from CMake's runtime dependency sets and packaging/macos/fixup_bundle.cmake rewrites their
# references with install_name_tool.
#
#   Cumadh.app/Contents/
#     Info.plist                  bundle identity, version, the .cumadh document type
#     MacOS/cumadh                   LC_RPATH @executable_path/../Frameworks
#     Frameworks/                 Qt, OpenImageIO, ... (vcpkg dylibs), libvulkan.1.dylib, libMoltenVK.dylib
#     PlugIns/platforms/          libqcocoa.dylib (Qt cannot open a window without it)
#     PlugIns/styles/             libqmacstyle.dylib
#     Resources/                  cumadh.icns, qt.conf, assets/, docs/, licenses/, LICENSE,
#                                 vulkan/icd.d/MoltenVK_icd.json

# The installed executable finds its libraries in Contents/Frameworks. Libraries loaded from
# there resolve @rpath through this too (dyld searches the main executable's LC_RPATH).
set_property(TARGET cumadh PROPERTY INSTALL_RPATH "@executable_path/../Frameworks")

# 1. Info.plist and the bundle's resources.
#
# CUMADH_BUNDLE_IDENTIFIER names the app to macOS for good: Gatekeeper, notarisation and the
# document-type registration all key on it, and changing it later makes macOS treat the app
# as a different one. The .cumadh type's identifier (UTI) is derived from it.
set(CUMADH_BUNDLE_IDENTIFIER "com.fiavaion.cumadh" CACHE STRING "The macOS bundle identifier of Cumadh.app (ADR-029)")
if(CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CUMADH_MACOS_MINIMUM_SYSTEM "${CMAKE_OSX_DEPLOYMENT_TARGET}")
else()
  set(CUMADH_MACOS_MINIMUM_SYSTEM "14.0") # the macos-clang presets' deployment target
endif()
configure_file("${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist.in"
  "${PROJECT_BINARY_DIR}/packaging/macos/Info.plist" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/packaging/macos/Info.plist"
  DESTINATION ${cumadh_bundle_dir}
  COMPONENT cumadh)
# qt.conf: Qt looks for its plugins in Contents/PlugIns, never in the build machine's Qt
# prefix compiled into libQt6Core.
install(FILES "${PROJECT_SOURCE_DIR}/packaging/macos/cumadh.icns" "${PROJECT_SOURCE_DIR}/packaging/macos/qt.conf"
  DESTINATION ${cumadh_bundle_dir}/Resources
  COMPONENT cumadh)

# 2. Qt's plugins, which Qt loads by path: the Cocoa platform integration and the macOS style,
#    the counterparts of the two the Windows package carries. Their own dependencies (QtGui,
#    QtWidgets, ...) join cumadh's runtime dependency set.
install(IMPORTED_RUNTIME_ARTIFACTS Qt6::QCocoaIntegrationPlugin
  RUNTIME_DEPENDENCY_SET cumadh_runtime_dylibs
  LIBRARY DESTINATION ${cumadh_bundle_dir}/PlugIns/platforms
  COMPONENT cumadh)
if(TARGET Qt6::QMacStylePlugin)
  install(IMPORTED_RUNTIME_ARTIFACTS Qt6::QMacStylePlugin
    RUNTIME_DEPENDENCY_SET cumadh_runtime_dylibs
    LIBRARY DESTINATION ${cumadh_bundle_dir}/PlugIns/styles
    COMPONENT cumadh)
endif()

# 3. The dylibs cumadh and the plugins load, found transitively from their load commands through
#    their build-tree LC_RPATHs, with vcpkg's lib folder as the fallback. The system's own
#    libraries (/usr/lib, /System/Library, which live in the dyld shared cache, not on disk) are
#    left out. Symlink chains (libQt6Core.6.dylib -> libQt6Core.6.11.2.dylib) are kept.
install(RUNTIME_DEPENDENCY_SET cumadh_runtime_dylibs
  DESTINATION ${cumadh_bundle_dir}/Frameworks
  COMPONENT cumadh
  DIRECTORIES "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib"
  PRE_EXCLUDE_REGEXES "^/usr/lib/" "^/System/Library/"
  POST_EXCLUDE_REGEXES "^/usr/lib/" "^/System/Library/")

# 4. Vulkan: the Khronos Vulkan loader and MoltenVK (Vulkan on Metal), both Apache-2.0, inside
#    the bundle, as macOS has no Vulkan of its own (PRD: macOS through MoltenVK). Cumadh links
#    neither (ADR-005): Qt opens the loader at run time, by the path the platform layer gives it
#    in QT_VULKAN_LIB (platform/vulkan_environment.h), and the loader finds MoltenVK through the
#    driver manifest it looks for in the bundle's Resources/vulkan/icd.d. vcpkg has no MoltenVK
#    port, so both come from the LunarG Vulkan SDK for macOS (VULKAN_SDK, preferred: universal
#    binaries built for old macOS versions) or Homebrew (vulkan-loader, molten-vk: built for the
#    machine's own macOS version and architecture). CUMADH_MACOS_VULKAN_LIBRARY_DIR overrides both.
set(CUMADH_MACOS_VULKAN_LIBRARY_DIR "" CACHE PATH
  "Folder with the libvulkan.1.dylib and libMoltenVK.dylib to ship in Cumadh.app (default: $VULKAN_SDK/lib, else Homebrew's)")
find_file(CUMADH_MACOS_VULKAN_LOADER libvulkan.1.dylib
  HINTS "${CUMADH_MACOS_VULKAN_LIBRARY_DIR}" "$ENV{VULKAN_SDK}/lib"
        /opt/homebrew/opt/vulkan-loader/lib /usr/local/opt/vulkan-loader/lib
  NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
find_file(CUMADH_MACOS_MOLTENVK libMoltenVK.dylib
  HINTS "${CUMADH_MACOS_VULKAN_LIBRARY_DIR}" "$ENV{VULKAN_SDK}/lib"
        /opt/homebrew/opt/molten-vk/lib /usr/local/opt/molten-vk/lib
  NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
if(CUMADH_MACOS_VULKAN_LOADER AND CUMADH_MACOS_MOLTENVK)
  # The files themselves, not the symlinks to them (libvulkan.1.dylib -> libvulkan.1.4.x.dylib).
  file(REAL_PATH "${CUMADH_MACOS_VULKAN_LOADER}" vulkan_loader_file)
  file(REAL_PATH "${CUMADH_MACOS_MOLTENVK}" moltenvk_file)
  install(FILES "${vulkan_loader_file}" DESTINATION ${cumadh_bundle_dir}/Frameworks RENAME libvulkan.1.dylib COMPONENT cumadh)
  install(FILES "${moltenvk_file}" DESTINATION ${cumadh_bundle_dir}/Frameworks RENAME libMoltenVK.dylib COMPONENT cumadh)
  # Cumadh's own driver manifest: the path is relative to the manifest (icd.d -> Contents).
  install(FILES "${PROJECT_SOURCE_DIR}/packaging/macos/MoltenVK_icd.json"
    DESTINATION ${cumadh_bundle_dir}/Resources/vulkan/icd.d
    COMPONENT cumadh)
  # Both are under the Apache License 2.0 (neither has a NOTICE file): its terms, as in Cumadh's
  # own LICENSE up to the end of the terms (the appendix after it names Cumadh's authors).
  file(READ "${PROJECT_SOURCE_DIR}/LICENSE" license_text)
  string(FIND "${license_text}" "END OF TERMS AND CONDITIONS" terms_end)
  string(SUBSTRING "${license_text}" 0 ${terms_end} apache_terms)
  foreach(library IN ITEMS "vulkan-loader|the Khronos Vulkan loader (https://github.com/KhronosGroup/Vulkan-Loader)"
                           "moltenvk|MoltenVK (https://github.com/KhronosGroup/MoltenVK)")
    string(REPLACE "|" ";" library "${library}")
    list(GET library 0 library_file)
    list(GET library 1 library_name)
    file(WRITE "${PROJECT_BINARY_DIR}/packaging/macos/${library_file}.txt"
      "${library_name} is licensed under the Apache License, Version 2.0:\n\n${apache_terms}END OF TERMS AND CONDITIONS\n")
    install(FILES "${PROJECT_BINARY_DIR}/packaging/macos/${library_file}.txt" DESTINATION ${cumadh_licenses_dir} COMPONENT cumadh)
  endforeach()
  message(STATUS "Cumadh.app will ship ${vulkan_loader_file} and ${moltenvk_file}")
else()
  # Configuring and building need neither (CI, development); only an install, which would
  # make an app that cannot start Vulkan, stops.
  install(CODE "message(FATAL_ERROR \"Cumadh.app needs libvulkan.1.dylib and libMoltenVK.dylib: install the LunarG Vulkan SDK and set VULKAN_SDK, or `brew install vulkan-loader molten-vk`, or set CUMADH_MACOS_VULKAN_LIBRARY_DIR, then configure again (docs/user/install-macos.md)\")"
    COMPONENT cumadh)
endif()

# 5. Last, once every file is in place: point every library reference into Frameworks, drop the
#    build machine's LC_RPATHs and sign every Mach-O ad hoc (packaging/macos/fixup_bundle.cmake).
#    QuadriFlow runs single-threaded on macOS (no OpenMP runtime, TD-015), so there is no libomp.
install(CODE "set(CUMADH_BUNDLE \"\${CMAKE_INSTALL_PREFIX}/Cumadh.app\")
include(\"${PROJECT_SOURCE_DIR}/packaging/macos/fixup_bundle.cmake\")"
  COMPONENT cumadh)
