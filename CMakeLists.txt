cmake_minimum_required(VERSION 3.28)

project(cumadh
  VERSION 0.1.0
  DESCRIPTION "Cumadh: free, open-source digital sculpting"
  LANGUAGES CXX)

# macOS: the viewport's Metal layer (src/platform/viewport_surface_apple.mm, ADR-036) is
# Objective-C++. Enabled here, the directory common to cumadh_platform_gui and the
# application that links it.
if(APPLE)
  enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CumadhTargets)

enable_testing()

find_package(Threads REQUIRED) # the BVH build orders large bases on several threads
find_package(spdlog CONFIG REQUIRED)
find_package(Catch2 3 CONFIG REQUIRED)
find_package(FastFloat CONFIG REQUIRED)
# MikkTSpace (zlib licence), the tangent space every baker and renderer agrees on
# (src/bake/tangent_space.h). A static C library from vcpkg port `mikktspace`.
find_package(mikktspace CONFIG REQUIRED)
# OpenSubdiv (PRD D6), CPU only: vcpkg port without features, so no GPU backends, OpenMP
# or TBB. Its package names the library osdCPU_static on static triplets (Windows) and
# osdCPU on dynamic ones (macOS, Linux).
find_package(OpenSubdiv CONFIG REQUIRED)
# OpenImageIO (RESEARCH §5): EXR, TIFF, PNG and JPEG files, used only inside src/io/image
# (ADR-015). The vcpkg port without features: no tools, Python, ffmpeg, libraw or OpenCV.
find_package(OpenImageIO CONFIG REQUIRED)
# minizip-ng (zlib licence, RESEARCH §5): the .cumadh project's zip container, used only
# inside src/io/project (ADR-020). Already built for OpenImageIO's OpenColorIO.
find_package(minizip-ng CONFIG REQUIRED)
if(TARGET OpenSubdiv::osdCPU_static)
  set(CUMADH_OPENSUBDIV_TARGET OpenSubdiv::osdCPU_static)
else()
  set(CUMADH_OPENSUBDIV_TARGET OpenSubdiv::osdCPU)
endif()
# Vulkan headers always come from vcpkg, whether Qt is built by vcpkg (local default,
# manifest feature "qt") or is a prebuilt official Qt found via CMAKE_PREFIX_PATH (CI).
find_package(VulkanHeaders CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
# 6.7: QVulkanWindow::setEnabledFeaturesModifier(EnabledFeatures2Modifier) and
# qt_add_translations(TARGETS ...). LinguistTools provides lupdate/lrelease.
find_package(Qt6 6.7 REQUIRED COMPONENTS Gui Widgets LinguistTools)
# Qt's private GUI API, for two things with no public equivalent: the Windows tablet API
# switch (src/platform/tablet_api_windows.cpp) and injecting tablet events in the tablet
# smoke test (src/app/smoke_tablet.cpp). From Qt 6.10 private modules are separate
# packages; Qt warns that private APIs may change between releases, which is accepted.
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.10)
  set(QT_NO_PRIVATE_MODULE_WARNING ON)
  find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()

add_subdirectory(src)
add_subdirectory(tests)
# tools/brush_thumbnails: the brush thumbnail generator and its --check test (assets/README.md).
add_subdirectory(tools/brush_thumbnails)
# `cmake --install`: a self-contained copy of the app, packaged by tools/package_windows.py.
include(CumadhInstall)

# PRD D4: everything below the UI layer must stay Qt- and Vulkan-free.
foreach(headless_target IN ITEMS cumadh_core cumadh_sculpt cumadh_bake cumadh_remesh cumadh_quadriflow cumadh_paint cumadh_uv cumadh_uv_solver cumadh_xatlas cumadh_io cumadh_platform
                                 cumadh_headless cumadh_multires_bench cumadh_vdm_assets cumadh_paint_bench cumadh_remesh_bench
                                 cumadh_fbx_export_sample cumadh_brush_thumbnails)
  cumadh_assert_no_qt_or_vulkan(${headless_target})
endforeach()
# ADR-015: image files are read and written by cumadh_io alone.
foreach(engine_target IN ITEMS cumadh_core cumadh_sculpt cumadh_bake cumadh_remesh cumadh_paint cumadh_uv)
  cumadh_assert_no_image_codecs(${engine_target})
  # ADR-020: the zip container is cumadh_io's.
  cumadh_assert_link_graph_excludes(${engine_target} "minizip" "the zip library (ADR-020: only cumadh_io links minizip-ng)")
endforeach()
