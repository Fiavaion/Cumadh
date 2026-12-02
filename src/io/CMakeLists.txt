# cumadh_io: file formats. Qt- and Vulkan-free so headless tools and tests can use it.

# ufbx (MIT) is vendored as its single C file: vcpkg has no port at our baseline.
# It is third-party code, so it gets neither our warning flags nor clang-format.
enable_language(C)
set(CUMADH_UFBX_DIR "${PROJECT_SOURCE_DIR}/third_party/ufbx")
add_library(cumadh_ufbx STATIC "${CUMADH_UFBX_DIR}/ufbx.c" "${CUMADH_UFBX_DIR}/ufbx.h")
target_include_directories(cumadh_ufbx SYSTEM PUBLIC "${CUMADH_UFBX_DIR}")

add_library(cumadh_io STATIC
  byte_order.h
  export/export_scene.h
  export/export_scene.cpp
  export/export_types.h
  export/fbx_export.h
  export/fbx_export.cpp
  export/obj_export.h
  export/obj_export.cpp
  fbx.h
  fbx.cpp
  file_util.h
  file_util.cpp
  image/image_io.h
  image/image_io.cpp
  image/image_tiles.h
  image/image_tiles.cpp
  image/udim.h
  image/udim.cpp
  import.h
  import.cpp
  mesh_read_result.h
  obj.h
  obj.cpp
  ply.h
  ply.cpp
  project/project.h
  project/project_blobs.h
  project/project_blobs.cpp
  project/project_layout.h
  project/project_layout.cpp
  project/project_migrate.h
  project/project_migrate.cpp
  project/project_snapshot.h
  project/project_snapshot.cpp
  project/project_source.h
  project/project_read.cpp
  project/project_write.cpp
  project/zip_archive.h
  project/zip_archive.cpp
  starter_library.h
  starter_library.cpp
  stl.h
  stl.cpp)

# OpenImageIO is private to cumadh_io (ADR-015): no cumadh_io header names it, so nothing that
# links cumadh_io sees its headers through this target.
# minizip-ng (zlib licence) is private to cumadh_io too (ADR-020): only
# project/zip_archive.cpp includes it. cumadh_paint is public: project.h carries paint
# documents.
# cumadh_remesh is private: export writes decimated copies (remesh/decimate.h, PRD M5).
# cumadh_platform is private: the project writer flushes its file before the rename
# (platform/file_sync.h, ADR-028).
target_link_libraries(cumadh_io PUBLIC cumadh_core cumadh_paint
  PRIVATE FastFloat::fast_float cumadh_ufbx cumadh_remesh cumadh_platform OpenImageIO::OpenImageIO MINIZIP::minizip-ng)
cumadh_set_warnings(cumadh_io)
