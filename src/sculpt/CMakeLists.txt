# cre_sculpt: the brush engine's Qt- and Vulkan-free half (ARCHITECTURE §1, §3-§5):
# falloff curves, brush presets and stroke sampling. Must never link Qt or Vulkan
# (PRD D4); the top-level CMakeLists.txt checks it.
add_library(cre_sculpt STATIC
  arc_length_resampler.h
  arc_length_resampler.cpp
  brush_preset.h
  brush_preset.cpp
  falloff_curve.h
  falloff_curve.cpp
  json_number.h
  json_number.cpp
  stroke_sampler.h
  stroke_sampler.cpp)

target_link_libraries(cre_sculpt PUBLIC cre_core)
target_compile_features(cre_sculpt PUBLIC cxx_std_20)
cre_set_warnings(cre_sculpt)
cre_set_deterministic_fp(cre_sculpt)
