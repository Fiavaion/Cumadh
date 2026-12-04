# cumadh_remesh: the quad remesher and detail reprojection (ARCHITECTURE §1 engines, PRD M5,
# ADR-024): QuadriFlow (third_party/quadriflow, PRD D6) behind quad_remesh.h, the output's
# clean-up, symmetric remeshing, the frozen region's border, reprojecting the old mesh's
# detail onto levels of the new base (a search of the old surface that cannot cross a fold,
# reproject.h), the undo command that swaps the meshes, and quadric decimation (for export and
# to coarsen a dense source before QuadriFlow). Must never link Qt or Vulkan
# (PRD D4); the top-level CMakeLists.txt checks it.
add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/quadriflow" "${CMAKE_CURRENT_BINARY_DIR}/quadriflow")

add_library(cumadh_remesh STATIC
  bridges.h
  bridges.cpp
  cage_fit.h
  cage_fit.cpp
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
  mesh_pieces.h
  mesh_pieces.cpp
  quad_remesh.h
  quad_remesh.cpp
  remesh.h
  remesh.cpp
  remesh_command.h
  remesh_command.cpp
  remesh_density.h
  remesh_density.cpp
  remesh_options.h
  remesh_piece.h
  remesh_piece.cpp
  reproject.h
  reproject.cpp
  symmetry_cut.h
  symmetry_cut.cpp
  vertex_smoothing.h
  vertex_smoothing.cpp)

target_link_libraries(cumadh_remesh PUBLIC cumadh_core PRIVATE cumadh_bake cumadh_quadriflow)
target_compile_features(cumadh_remesh PUBLIC cxx_std_20)
cumadh_set_warnings(cumadh_remesh)
cumadh_set_deterministic_fp(cumadh_remesh)
