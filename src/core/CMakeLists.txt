# cre_core: maths, mesh, multires, undo, scene, input, settings files, logging. Must never
# link Qt or Vulkan (PRD D4).
add_library(cre_core STATIC
  bvh/base_bvh.h
  bvh/base_bvh.cpp
  bvh/level_bvh.h
  bvh/level_bvh.cpp
  bvh/vertex_patch.h
  bvh/vertex_patch.cpp
  image/image.h
  image/image.cpp
  image/image_cache.h
  image/image_cache.cpp
  image/udim.h
  image/udim.cpp
  material/light_rig.h
  material/light_rig.cpp
  material/material.h
  material/material.cpp
  math/vec.h
  math/mat4.h
  math/bounds.h
  math/ray.h
  math/parallel_for.h
  math/run_catching.h
  math/stats.h
  math/stats.cpp
  math/worker_pool.h
  math/worker_pool.cpp
  mesh/mesh.h
  mesh/mesh.cpp
  mesh/adjacency.h
  mesh/adjacency.cpp
  mesh/edges.h
  mesh/edges.cpp
  mesh/freeze_mask.h
  mesh/freeze_mask.cpp
  mesh/index_map.h
  mesh/normals.h
  mesh/normals.cpp
  mesh/primitives.h
  mesh/primitives.cpp
  mesh/raycast.h
  mesh/raycast.cpp
  mesh/tangents.h
  mesh/tangents.cpp
  mesh/triangulate.h
  mesh/topological_mirror.h
  mesh/topological_mirror.cpp
  mesh/triangulate.cpp
  multires/memory_estimate.h
  multires/memory_estimate.cpp
  multires/mirror_levels.h
  multires/mirror_levels.cpp
  multires/multires_mesh.h
  multires/multires_mesh.cpp
  multires/partial_resmooth.h
  multires/partial_resmooth.cpp
  multires/sculpt_layers.h
  multires/sculpt_layers.cpp
  multires/subdivision.h
  multires/subdivision.cpp
  multires/tangent_frame.h
  multires/tangent_frame.cpp
  undo/command.h
  undo/freeze_commands.h
  undo/freeze_commands.cpp
  undo/level_commands.h
  undo/level_commands.cpp
  undo/layer_commands.h
  undo/layer_commands.cpp
  undo/multires_access.h
  undo/multires_access.cpp
  undo/stroke_delta.h
  undo/stroke_delta.cpp
  undo/undo_stack.h
  undo/undo_stack.cpp
  scene/camera.h
  scene/camera.cpp
  scene/camera_bookmarks.h
  scene/navigation.h
  scene/navigation.cpp
  scene/scene.h
  scene/scene.cpp
  scene/uv_controls.h
  input/hotkey_map.h
  input/hotkey_map.cpp
  input/input_recorder.h
  input/input_recorder.cpp
  input/navigation_controller.h
  input/navigation_controller.cpp
  input/navigation_scheme.h
  input/navigation_scheme.cpp
  input/pointer_sample.h
  input/pointer_sample.cpp
  json/json.h
  json/json.cpp
  log/log.h
  log/log.cpp)

target_include_directories(cre_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cre_core PUBLIC spdlog::spdlog Threads::Threads PRIVATE FastFloat::fast_float ${CRE_OPENSUBDIV_TARGET})
# OpenSubdiv's headers use M_PI, which MSVC's <cmath> defines only on request. Only
# subdivision.cpp includes them, and it must see the definition before any <cmath>.
set_source_files_properties(multires/subdivision.cpp PROPERTIES COMPILE_DEFINITIONS _USE_MATH_DEFINES)
target_compile_features(cre_core PUBLIC cxx_std_20)
cre_set_warnings(cre_core)
cre_set_deterministic_fp(cre_core)
