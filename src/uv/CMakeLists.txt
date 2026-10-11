# cre_uv: Auto UV (ARCHITECTURE §1 engines, PRD M5, ADR-025): unwrapping with xatlas,
# protect / attract and seam controls, symmetry, packing into UDIM tiles with a margin,
# the commands that apply them, and the measurements the acceptance tests use. Must never
# link Qt or Vulkan (PRD D4); the top-level CMakeLists.txt checks it.

add_subdirectory(xatlas) # cre_xatlas

add_library(cre_uv STATIC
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

target_link_libraries(cre_uv PUBLIC cre_core PRIVATE cre_xatlas)
target_compile_features(cre_uv PUBLIC cxx_std_20)
cre_set_warnings(cre_uv)
cre_set_deterministic_fp(cre_uv)
