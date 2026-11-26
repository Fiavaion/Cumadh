# Script mode: fails if a source under one of DIRS includes a header it must not.
#
#   cmake "-DDIRS=<dir>;<dir>" [-DPATTERN=<regex> -DWHAT=<text>] [-DALLOW=<file>;<file>]
#         -P CheckHeadlessIncludes.cmake
#
# PATTERN replaces the default list of forbidden headers (below) and WHAT names them in
# the message; ALLOW lists source file names (no folder) that may include them. ADR-020
# uses both to keep the zip library in src/io/project/zip_archive.cpp alone.
#
# PRD D4 and ADR-015: the core and the engines (src/core, src/sculpt, and src/bake and
# src/paint once they exist) include no Qt, no Vulkan and no image codec. The link-graph
# check (cumadh_assert_no_qt_or_vulkan) cannot see a stray include: vcpkg puts every
# package's headers in one include folder, which any vcpkg dependency (spdlog) already
# adds, so `#include <OpenImageIO/imageio.h>` would compile in core, and link too inside
# any executable that also links cumadh_io. This reads the sources themselves, at test time.

cmake_minimum_required(VERSION 3.28) # script mode: IN_LIST (CMP0057) and cmake_path need it

if(NOT DEFINED DIRS)
  message(FATAL_ERROR "CheckHeadlessIncludes: DIRS is not set")
endif()

# Qt (<QString>, <QtCore/...>), Vulkan (<vulkan/...>, VMA), and the image codecs
# OpenImageIO pulls in. Case-sensitive, so <queue> is not Qt.
# Also minizip-ng (mz*.h, zip.h, unzip.h) and zlib: the .cumadh zip container is cumadh_io's
# (ADR-020).
set(forbidden "^[ \t]*#[ \t]*include[ \t]*[<\"](Q[A-Za-z]|vulkan/|vk_mem_alloc|OpenImageIO/|OpenEXR/|Imath/|tiffio|png\\.h|jpeglib|OpenColorIO/|mz[_.]|minizip|zip\\.h|unzip\\.h|zlib\\.h)")
set(what "Qt, Vulkan, an image codec or the zip library (PRD D4, ADR-015, ADR-020)")
if(DEFINED PATTERN)
  set(forbidden "^[ \t]*#[ \t]*include[ \t]*[<\"](${PATTERN})")
  set(what "${WHAT}")
endif()

set(checked 0)
set(problems "")
foreach(dir IN LISTS DIRS)
  if(NOT IS_DIRECTORY "${dir}")
    continue()
  endif()
  file(GLOB_RECURSE sources "${dir}/*.h" "${dir}/*.hpp" "${dir}/*.cpp")
  foreach(source IN LISTS sources)
    cmake_path(GET source FILENAME name)
    if(name IN_LIST ALLOW)
      continue()
    endif()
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
  message(FATAL_ERROR "Sources include ${what}:${problems}")
endif()
message(STATUS "OK: ${checked} sources include no header of ${what}.")
