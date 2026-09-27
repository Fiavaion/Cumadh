# cre_core: maths, mesh, scene, logging. Must never link Qt or Vulkan (PRD D4).
add_library(cre_core STATIC
  math/vec.h
  math/mat4.h
  math/bounds.h
  mesh/mesh.h
  mesh/mesh.cpp
  mesh/adjacency.h
  mesh/adjacency.cpp
  mesh/edges.h
  mesh/edges.cpp
  mesh/normals.h
  mesh/normals.cpp
  mesh/triangulate.h
  mesh/triangulate.cpp
  scene/camera.h
  scene/camera.cpp
  log/log.h
  log/log.cpp)

target_include_directories(cre_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cre_core PUBLIC spdlog::spdlog)
target_compile_features(cre_core PUBLIC cxx_std_20)
cre_set_warnings(cre_core)
