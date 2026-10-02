# Script mode: fails if a source under one of DIRS includes a header it must not.
#
#   cmake "-DDIRS=<dir>;<dir>" -P CheckHeadlessIncludes.cmake
#
# PRD D4 and ADR-015: the core and the engines (src/core, src/sculpt, and src/bake and
# src/paint once they exist) include no Qt, no Vulkan and no image codec. The link-graph
# check (cre_assert_no_qt_or_vulkan) cannot see a stray include: vcpkg puts every
# package's headers in one include folder, which any vcpkg dependency (spdlog) already
# adds, so `#include <OpenImageIO/imageio.h>` would compile in core, and link too inside
# any executable that also links cre_io. This reads the sources themselves, at test time.

if(NOT DEFINED DIRS)
  message(FATAL_ERROR "CheckHeadlessIncludes: DIRS is not set")
endif()

# Qt (<QString>, <QtCore/...>), Vulkan (<vulkan/...>, VMA), and the image codecs
# OpenImageIO pulls in. Case-sensitive, so <queue> is not Qt.
set(forbidden "^[ \t]*#[ \t]*include[ \t]*[<\"](Q[A-Za-z]|vulkan/|vk_mem_alloc|OpenImageIO/|OpenEXR/|Imath/|tiffio|png\\.h|jpeglib|OpenColorIO/)")

set(checked 0)
set(problems "")
foreach(dir IN LISTS DIRS)
  if(NOT IS_DIRECTORY "${dir}")
    continue()
  endif()
  file(GLOB_RECURSE sources "${dir}/*.h" "${dir}/*.hpp" "${dir}/*.cpp")
  foreach(source IN LISTS sources)
    math(EXPR checked "${checked} + 1")
    file(STRINGS "${source}" lines REGEX "${forbidden}")
    foreach(line IN LISTS lines)
      string(APPEND problems "\n  ${source}: ${line}")
    endforeach()
  endforeach()
endforeach()

if(checked EQUAL 0)
  message(FATAL_ERROR "CheckHeadlessIncludes: no sources found under ${DIRS}; cannot trust the check")
endif()
if(problems)
  message(FATAL_ERROR "Headless sources include Qt, Vulkan or an image codec (PRD D4, ADR-015):${problems}")
endif()
message(STATUS "OK: ${checked} headless sources include no Qt, Vulkan or image codec header.")
