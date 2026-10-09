# Install rules: `cmake --install <build dir> --config Release --prefix <staging>` lays out
# a self-contained copy of Cré that runs from any folder, the input of the Windows
# installer (packaging/windows, tools/package_windows.py; ADR-027).
#
# Layout: flat, cre.exe at the prefix's root with everything it reads at run time beside
# it, as in the build tree. The app finds its stamps, stencils and environment as
# <dir of cre.exe>/assets (app/alpha_shelf.h defaultAssetsDirectory); shaders (SPIR-V)
# and interface translations (.qm) are compiled into cre.exe, so nothing else is looked up
# by path. The install folder is read-only to the app: user data goes to QStandardPaths
# locations (app/preferences/app_preferences.h).
#
# macOS (DMG) and Linux (AppImage) packaging are later M6 slices with their own layouts;
# until then these rules install the same flat layout there, with libraries found through
# RPATH as in the build tree.

# CMake 4.1+: match the DLL exclusion patterns below against normalised paths.
if(POLICY CMP0207)
  cmake_policy(SET CMP0207 NEW)
endif()

# Windows: the DLLs cre.exe loads are collected below (step 1).
if(WIN32)
  set(cre_runtime_set RUNTIME_DEPENDENCY_SET cre_runtime_dlls)
endif()
install(TARGETS cre
  ${cre_runtime_set}
  RUNTIME DESTINATION .
  COMPONENT cre)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/"
  DESTINATION assets
  COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE"
  DESTINATION .
  COMPONENT cre)

# Third-party licence texts, which the BSD, MIT, Apache-2 and LGPL licences ask a binary
# distribution to carry (RESEARCH §5): licenses/<library>.txt for every library whose code
# is in cre.exe or a DLL beside it. vcpkg keeps each port's text as share/<port>/copyright.
set(cre_vcpkg_runtime_ports
  qtbase double-conversion pcre2 md4c zlib libpng                        # Qt and its libraries
  openimageio openexr imath openjph libdeflate libjpeg-turbo libspng tiff # image files
  opencolorio expat yaml-cpp pystring robin-map                          # OpenImageIO's
  minizip-ng spdlog fmt opensubdiv mikktspace fast-float eigen3
  vulkan-headers vulkan-memory-allocator)
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
  foreach(port IN LISTS cre_vcpkg_runtime_ports)
    set(text "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${port}/copyright")
    if(EXISTS "${text}")
      install(FILES "${text}" DESTINATION licenses RENAME "${port}.txt" COMPONENT cre)
    else()
      # A prebuilt Qt (CI) has no vcpkg copyright file; packaging uses vcpkg's Qt.
      message(STATUS "No licence text for ${port} at ${text}; not installed")
    endif()
  endforeach()
endif()
install(FILES "${PROJECT_SOURCE_DIR}/third_party/quadriflow/LICENSE.txt"
  DESTINATION licenses RENAME quadriflow.txt COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/quadriflow/3rd/lemon-1.3.1/LICENSE"
  DESTINATION licenses RENAME lemon.txt COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/quadriflow/3rd/boykov_kolmogorov/LICENSE"
  DESTINATION licenses RENAME boykov_kolmogorov.txt COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/xatlas/LICENSE"
  DESTINATION licenses RENAME xatlas.txt COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/ufbx/LICENSE"
  DESTINATION licenses RENAME ufbx.txt COMPONENT cre)

if(WIN32)
  # Packaging is release-only: a Debug install would need the debug C++ runtime, which may
  # not be redistributed.
  #
  # 1. The DLLs cre.exe loads, found transitively from its imports: Qt, OpenImageIO and its
  #    image libraries, spdlog, fmt... Searched in the build output folder first (the
  #    post-build step copies every DLL there), then Qt's own bin folder. Windows' own
  #    DLLs (System32, API sets) are left out; the Vulkan loader (vulkan-1.dll) comes with
  #    the GPU driver and is never shipped.
  install(RUNTIME_DEPENDENCY_SET cre_runtime_dlls
    DESTINATION .
    COMPONENT cre
    DIRECTORIES "$<TARGET_FILE_DIR:cre>" "$<TARGET_FILE_DIR:Qt6::Core>"
    PRE_EXCLUDE_REGEXES "^api-ms-.*" "^ext-ms-.*" "^vulkan-1\\.dll$"
    # The C++ and OpenMP runtimes are installed by step 3 from the compiler's
    # redistributable folder, not from wherever this machine happens to have them.
    POST_EXCLUDE_REGEXES ".*[/\\\\][Ss]ystem32[/\\\\].*" ".*[/\\\\][Ww]in[Ss]x[Ss][/\\\\].*")

  # 2. Qt's plugins, which Qt loads by path: the Windows platform integration (without it
  #    Qt cannot open a window) and the Windows 11 style. The same two the build tree
  #    carries (src/app/CMakeLists.txt), so every smoke test has run with exactly this
  #    set. No image-format plugins: images are read through OpenImageIO (ADR-015).
  #    qt.conf points Qt at this folder, so an installed copy never looks in the build
  #    machine's Qt prefix compiled into Qt6Core.dll.
  install(FILES "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
    DESTINATION platforms
    COMPONENT cre)
  install(FILES "$<TARGET_FILE:Qt6::QModernWindowsStylePlugin>"
    DESTINATION styles
    COMPONENT cre)
  install(FILES "${PROJECT_SOURCE_DIR}/packaging/windows/qt.conf"
    DESTINATION .
    COMPONENT cre)

  # 3. The Visual C++ runtime, app-local (ADR-027): msvcp140*, vcruntime140*, concrt140
  #    and vcomp140 (OpenMP, for QuadriFlow's field solves, ADR-024) from Visual Studio's
  #    redistributable folder. The Universal CRT is part of Windows 10 and 11.
  set(CMAKE_INSTALL_OPENMP_LIBRARIES TRUE)
  set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT cre)
  include(InstallRequiredSystemLibraries)
endif()
