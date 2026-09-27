# cre_io: file formats. Qt- and Vulkan-free so headless tools and tests can use it.

# ufbx (MIT) is vendored as its single C file: vcpkg has no port at our baseline.
# It is third-party code, so it gets neither our warning flags nor clang-format.
enable_language(C)
set(CRE_UFBX_DIR "${PROJECT_SOURCE_DIR}/third_party/ufbx")
add_library(cre_ufbx STATIC "${CRE_UFBX_DIR}/ufbx.c" "${CRE_UFBX_DIR}/ufbx.h")
target_include_directories(cre_ufbx SYSTEM PUBLIC "${CRE_UFBX_DIR}")

add_library(cre_io STATIC
  byte_order.h
  fbx.h
  fbx.cpp
  file_util.h
  file_util.cpp
  load_mesh.h
  load_mesh.cpp
  mesh_read_result.h
  obj.h
  obj.cpp
  ply.h
  ply.cpp
  stl.h
  stl.cpp)

target_link_libraries(cre_io PUBLIC cre_core PRIVATE FastFloat::fast_float cre_ufbx)
cre_set_warnings(cre_io)
