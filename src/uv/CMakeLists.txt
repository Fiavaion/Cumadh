# cumadh_uv: Auto UV (ARCHITECTURE §1 engines, PRD M5, ADR-025): unwrapping with xatlas,
# protect / attract and seam controls, symmetry, packing into UDIM tiles with a margin,
# the commands that apply them, and the measurements the acceptance tests use. Must never
# link Qt or Vulkan (PRD D4); the top-level CMakeLists.txt checks it.

add_subdirectory(xatlas) # cumadh_xatlas
add_subdirectory(solver) # cumadh_uv_solver

add_library(cumadh_uv STATIC
  few_seams.h
  few_seams.cpp
  unwrap.h
  unwrap.cpp
  uv_commands.h
  uv_commands.cpp
  uv_metrics.h
  uv_metrics.cpp
  uv_pack.h
  uv_pack.cpp
  uv_seams.h
  uv_seams.cpp
  uv_symmetry.h
  uv_symmetry.cpp
  xatlas_support.h
  xatlas_support.cpp)

target_link_libraries(cumadh_uv PUBLIC cumadh_core PRIVATE cumadh_xatlas cumadh_uv_solver)
target_compile_features(cumadh_uv PUBLIC cxx_std_20)
cumadh_set_warnings(cumadh_uv)
cumadh_set_deterministic_fp(cumadh_uv)
