# Install rules: `cmake --install <build dir> --config Release --prefix <staging>` lays out
# a self-contained copy of Cumadh, the input of each platform's package:
#
#   Windows  flat (ADR-027): cumadh.exe at the prefix's root with everything it reads at run time
#            beside it, as in the build tree: DLLs, Qt's plugins, qt.conf, assets/, docs/, licenses/.
#            Packaged by packaging/windows and tools/package_windows.py.
#   macOS    Cumadh.app (ADR-029, cmake/CumadhInstallMacOS.cmake): Contents/MacOS/cumadh, the dylibs
#            and the Vulkan loader and MoltenVK in Contents/Frameworks, Qt's plugins in
#            Contents/PlugIns, assets, docs, licences, icon and qt.conf in Contents/Resources.
#            Packaged by tools/package_macos.sh.
#   Linux    an FHS tree (ADR-029, cmake/CumadhInstallLinux.cmake): bin/cumadh, plugins/,
#            share/cumadh/assets, share/cumadh/docs, share/doc/cumadh, the desktop file, icon and MIME type; the
#            prefix
#            is an AppDir's usr/, whose libraries linuxdeploy adds (tools/package_linux.sh).
#
# The app finds its stamps, stencils, environment and tutorial scene through the assets folder of
# whichever layout it runs from (app/alpha_shelf.h defaultAssetsDirectory), and the user guide
# (docs/user, ADR-030) through the docs folder beside it (app/help/docs_locator.h); shaders (SPIR-V) and
# interface translations (.qm) are compiled into the executable, so nothing else is looked up
# by path. The install folder is read-only to the app: user data goes to QStandardPaths
# locations (app/preferences/app_preferences.h). Packaging is release-only.

# CMake 4.1+: match the DLL exclusion patterns below against normalised paths.
if(POLICY CMP0207)
  cmake_policy(SET CMP0207 NEW)
endif()

# Where each layout puts the executable, the assets, the user guide, Cumadh's LICENSE and the
# third-party licence texts, relative to the prefix.
if(WIN32)
  set(cumadh_bin_dir .)
  set(cumadh_assets_dir assets)
  set(cumadh_guide_dir docs)
  set(cumadh_doc_dir .)
  set(cumadh_licenses_dir licenses)
elseif(APPLE)
  set(cumadh_bundle_dir Cumadh.app/Contents)
  set(cumadh_bin_dir ${cumadh_bundle_dir}/MacOS)
  set(cumadh_assets_dir ${cumadh_bundle_dir}/Resources/assets)
  set(cumadh_guide_dir ${cumadh_bundle_dir}/Resources/docs)
  set(cumadh_doc_dir ${cumadh_bundle_dir}/Resources)
  set(cumadh_licenses_dir ${cumadh_bundle_dir}/Resources/licenses)
else()
  set(cumadh_bin_dir bin)
  set(cumadh_assets_dir share/cumadh/assets)
  set(cumadh_guide_dir share/cumadh/docs)
  set(cumadh_doc_dir share/doc/cumadh)
  set(cumadh_licenses_dir share/doc/cumadh/licenses)
endif()

# Windows: the DLLs cumadh.exe loads are collected below (step 1); macOS: the dylibs, in
# cmake/CumadhInstallMacOS.cmake. Linux leaves the libraries to linuxdeploy.
if(WIN32)
  set(cumadh_runtime_set RUNTIME_DEPENDENCY_SET cumadh_runtime_dlls)
elseif(APPLE)
  set(cumadh_runtime_set RUNTIME_DEPENDENCY_SET cumadh_runtime_dylibs)
endif()
install(TARGETS cumadh
  ${cumadh_runtime_set}
  RUNTIME DESTINATION ${cumadh_bin_dir}
  COMPONENT cumadh)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/"
  DESTINATION ${cumadh_assets_dir}
  COMPONENT cumadh)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/docs/user/"
  DESTINATION ${cumadh_guide_dir}
  COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE"
  DESTINATION ${cumadh_doc_dir}
  COMPONENT cumadh)

# Third-party licence texts, which the BSD, MIT, Apache-2 and LGPL licences ask a binary
# distribution to carry (RESEARCH §5): licenses/<library>.txt for every library whose code
# is in cumadh.exe or a DLL beside it. vcpkg keeps each port's text as share/<port>/copyright.
# A port missing from the triplet is skipped. The macOS and Linux additions come from the
# dependency survey, not yet from a built package (TD-037).
set(cumadh_vcpkg_runtime_ports
  qtbase double-conversion pcre2 md4c zlib libpng                        # Qt and its libraries
  harfbuzz freetype brotli bzip2                    # Qt's text shaping (HarfBuzz pulls in FreeType)
  openimageio openexr imath openjph libdeflate libjpeg-turbo libspng tiff # image files
  opencolorio expat yaml-cpp pystring robin-map                          # OpenImageIO's
  minizip-ng spdlog fmt opensubdiv mikktspace fast-float eigen3
  vulkan-headers vulkan-memory-allocator)
if(NOT WIN32)
  # What vcpkg's Qt also pulls in on macOS and Linux (RESEARCH §5, transitive table).
  list(APPEND cumadh_vcpkg_runtime_ports libb2 fontconfig libuuid sse2neon)
endif()
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
  foreach(port IN LISTS cumadh_vcpkg_runtime_ports)
    set(text "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${port}/copyright")
    if(EXISTS "${text}")
      install(FILES "${text}" DESTINATION ${cumadh_licenses_dir} RENAME "${port}.txt" COMPONENT cumadh)
    else()
      # A prebuilt Qt (CI) has no vcpkg copyright file; packaging uses vcpkg's Qt.
      message(STATUS "No licence text for ${port} at ${text}; not installed")
    endif()
  endforeach()
endif()
install(FILES "${PROJECT_SOURCE_DIR}/third_party/quadriflow/LICENSE.txt"
  DESTINATION ${cumadh_licenses_dir} RENAME quadriflow.txt COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/quadriflow/3rd/lemon-1.3.1/LICENSE"
  DESTINATION ${cumadh_licenses_dir} RENAME lemon.txt COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/quadriflow/3rd/boykov_kolmogorov/LICENSE"
  DESTINATION ${cumadh_licenses_dir} RENAME boykov_kolmogorov.txt COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/xatlas/LICENSE"
  DESTINATION ${cumadh_licenses_dir} RENAME xatlas.txt COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/ufbx/LICENSE"
  DESTINATION ${cumadh_licenses_dir} RENAME ufbx.txt COMPONENT cumadh)

if(WIN32)
  # Packaging is release-only: a Debug install would need the debug C++ runtime, which may
  # not be redistributed.
  #
  # 1. The DLLs cumadh.exe loads, found transitively from its imports: Qt, OpenImageIO and its
  #    image libraries, spdlog, fmt... Searched in the build output folder first (the
  #    post-build step copies every DLL there), then Qt's own bin folder. Windows' own
  #    DLLs (System32, API sets) are left out; the Vulkan loader (vulkan-1.dll) comes with
  #    the GPU driver and is never shipped.
  install(RUNTIME_DEPENDENCY_SET cumadh_runtime_dlls
    DESTINATION .
    COMPONENT cumadh
    DIRECTORIES "$<TARGET_FILE_DIR:cumadh>" "$<TARGET_FILE_DIR:Qt6::Core>"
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
    COMPONENT cumadh)
  install(FILES "$<TARGET_FILE:Qt6::QModernWindowsStylePlugin>"
    DESTINATION styles
    COMPONENT cumadh)
  install(FILES "${PROJECT_SOURCE_DIR}/packaging/windows/qt.conf"
    DESTINATION .
    COMPONENT cumadh)

  # 3. The Visual C++ runtime, app-local (ADR-027): msvcp140*, vcruntime140*, concrt140
  #    and vcomp140 (OpenMP, for QuadriFlow's field solves, ADR-024) from Visual Studio's
  #    redistributable folder. The Universal CRT is part of Windows 10 and 11.
  set(CMAKE_INSTALL_OPENMP_LIBRARIES TRUE)
  set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT cumadh)
  include(InstallRequiredSystemLibraries)
endif()

if(APPLE)
  include(CumadhInstallMacOS)
elseif(UNIX)
  include(CumadhInstallLinux)
endif()
