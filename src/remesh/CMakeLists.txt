# cre_remesh: the quad remesher and detail reprojection (ARCHITECTURE §1 engines, PRD M5,
# ADR-024): QuadriFlow (third_party/quadriflow, PRD D6) behind quad_remesh.h, the output's
# clean-up, symmetric remeshing, the frozen region's border, reprojecting the old mesh's
# detail onto levels of the new base (through the bake's ray casting correspondence,
# ADR-016), the undo command that swaps the meshes, and quadric decimation (for export and
# to coarsen a dense source before QuadriFlow). Must never link Qt or Vulkan
# (PRD D4); the top-level CMakeLists.txt checks it.
add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/quadriflow" "${CMAKE_CURRENT_BINARY_DIR}/quadriflow")

add_library(cre_remesh STATIC
  closest_point.h
  closest_point.cpp
  decimate.h
  decimate.cpp
  frozen_border.h
  frozen_border.cpp
  guide_field.h
  guide_field.cpp
  mesh_cleanup.h
  mesh_cleanup.cpp
  quad_remesh.h
  quad_remesh.cpp
  remesh.h
  remesh.cpp
  remesh_command.h
  remesh_command.cpp
  remesh_options.h
  reproject.h
  reproject.cpp
  symmetry_cut.h
  symmetry_cut.cpp
  vertex_smoothing.h
  vertex_smoothing.cpp)

target_link_libraries(cre_remesh PUBLIC cre_core PRIVATE cre_bake cre_quadriflow)
target_compile_features(cre_remesh PUBLIC cxx_std_20)
cre_set_warnings(cre_remesh)
cre_set_deterministic_fp(cre_remesh)
