cmake_minimum_required(VERSION 3.28)

project(cre
  VERSION 0.0.1
  DESCRIPTION "Cré: free, open-source digital sculpting"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CreTargets)

enable_testing()

find_package(spdlog CONFIG REQUIRED)
find_package(Catch2 3 CONFIG REQUIRED)
find_package(FastFloat CONFIG REQUIRED)
# Vulkan headers always come from vcpkg, whether Qt is built by vcpkg (local default,
# manifest feature "qt") or is a prebuilt official Qt found via CMAKE_PREFIX_PATH (CI).
find_package(VulkanHeaders CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
# 6.7: QVulkanWindow::setEnabledFeaturesModifier(EnabledFeatures2Modifier) and
# qt_add_translations(TARGETS ...). LinguistTools provides lupdate/lrelease.
find_package(Qt6 6.7 REQUIRED COMPONENTS Gui Widgets LinguistTools)

add_subdirectory(src)
add_subdirectory(tests)

# PRD D4: everything below the UI layer must stay Qt- and Vulkan-free.
foreach(headless_target IN ITEMS cre_core cre_io cre_platform cre_headless)
  cre_assert_no_qt_or_vulkan(${headless_target})
endforeach()
