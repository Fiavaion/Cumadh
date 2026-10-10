# cre_io: file formats. Qt- and Vulkan-free so headless tools and tests can use it.

# ufbx (MIT) is vendored as its single C file: vcpkg has no port at our baseline.
# It is third-party code, so it gets neither our warning flags nor clang-format.
enable_language(C)
set(CRE_UFBX_DIR "${PROJECT_SOURCE_DIR}/third_party/ufbx")
add_library(cre_ufbx STATIC "${CRE_UFBX_DIR}/ufbx.c" "${CRE_UFBX_DIR}/ufbx.h")
target_include_directories(cre_ufbx SYSTEM PUBLIC "${CRE_UFBX_DIR}")

add_library(cre_io STATIC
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
  stl.h
  stl.cpp)

# OpenImageIO is private to cre_io (ADR-015): no cre_io header names it, so nothing that
# links cre_io sees its headers through this target.
# minizip-ng (zlib licence) is private to cre_io too (ADR-020): only
# project/zip_archive.cpp includes it. cre_paint is public: project.h carries paint
# documents.
# cre_remesh is private: export writes decimated copies (remesh/decimate.h, PRD M5).
# cre_platform is private: the project writer flushes its file before the rename
# (platform/file_sync.h, ADR-028).
target_link_libraries(cre_io PUBLIC cre_core cre_paint
  PRIVATE FastFloat::fast_float cre_ufbx cre_remesh cre_platform OpenImageIO::OpenImageIO MINIZIP::minizip-ng)
cre_set_warnings(cre_io)
