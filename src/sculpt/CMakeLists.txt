# cre_sculpt: the brush engine's Qt- and Vulkan-free half (ARCHITECTURE §1, §3-§5):
# falloff curves, brush presets, stroke sampling, the brush operators (ops/), the
# stroke engine and its worker thread. Must never link Qt or Vulkan (PRD D4); the
# top-level CMakeLists.txt checks it.
add_library(cre_sculpt STATIC
  arc_length_resampler.h
  arc_length_resampler.cpp
  brush_preset.h
  brush_preset.cpp
  dab_region.h
  dab_region.cpp
  falloff_curve.h
  falloff_curve.cpp
  json_number.h
  json_number.cpp
  ops/brush_op.h
  ops/brush_op.cpp
  ops/grab_op.h
  ops/grab_op.cpp
  ops/sculpt_op.h
  ops/sculpt_op.cpp
  ops/smooth_op.h
  ops/smooth_op.cpp
  stroke_engine.h
  stroke_engine.cpp
  stroke_fixture.h
  stroke_fixture.cpp
  stroke_sampler.h
  stroke_sampler.cpp
  stroke_worker.h
  stroke_worker.cpp)

target_link_libraries(cre_sculpt PUBLIC cre_core)
target_compile_features(cre_sculpt PUBLIC cxx_std_20)
cre_set_warnings(cre_sculpt)
cre_set_deterministic_fp(cre_sculpt)
