# cumadh_sculpt: the brush engine's Qt- and Vulkan-free half (ARCHITECTURE §1, §3-§5):
# falloff curves, brush presets and their library, stamps and stencils (alpha images
# and their libraries), stroke sampling, the brush operators (ops/), the stroke engine
# and its worker thread. Must never link Qt or Vulkan (PRD D4); the
# top-level CMakeLists.txt checks it.
add_library(cumadh_sculpt STATIC
  alpha_image.h
  alpha_image.cpp
  alpha_library.h
  alpha_library.cpp
  arc_length_resampler.h
  arc_length_resampler.cpp
  brush_library.h
  brush_library.cpp
  brush_preset.h
  brush_preset.cpp
  dab_alpha.h
  dab_alpha.cpp
  dab_region.h
  dab_region.cpp
  falloff_curve.h
  falloff_curve.cpp
  freeze_stroke.h
  freeze_stroke.cpp
  frozen_filter.h
  frozen_filter.cpp
  json_fields.h
  json_fields.cpp
  json_number.h
  json_number.cpp
  ops/brush_op.h
  ops/brush_op.cpp
  ops/amplify_op.h
  ops/amplify_op.cpp
  ops/bulge_op.h
  ops/bulge_op.cpp
  ops/contrast_op.h
  ops/contrast_op.cpp
  ops/fill_op.h
  ops/fill_op.cpp
  ops/flatten_op.h
  ops/flatten_op.cpp
  ops/foamy_op.h
  ops/foamy_op.cpp
  ops/freeze_op.h
  ops/freeze_op.cpp
  ops/grab_op.h
  ops/grab_op.cpp
  ops/imprint_op.h
  ops/imprint_op.cpp
  ops/knife_op.h
  ops/knife_op.cpp
  ops/pinch_op.h
  ops/pinch_op.cpp
  ops/repeat_op.h
  ops/repeat_op.cpp
  ops/scrape_op.h
  ops/scrape_op.cpp
  ops/sculpt_op.h
  ops/sculpt_op.cpp
  ops/smear_op.h
  ops/smear_op.cpp
  ops/smooth_op.h
  ops/smooth_op.cpp
  ops/spray_op.h
  ops/spray_op.cpp
  ops/wax_op.h
  ops/wax_op.cpp
  stamp.h
  stamp.cpp
  stencil.h
  stencil.cpp
  stroke_engine.h
  stroke_engine.cpp
  stroke_fixture.h
  stroke_fixture.cpp
  stroke_sampler.h
  stroke_sampler.cpp
  stroke_worker.h
  stroke_worker.cpp
  symmetric_dabs.h
  symmetric_dabs.cpp
  symmetry.h
  symmetry.cpp)

target_link_libraries(cumadh_sculpt PUBLIC cumadh_core)
target_compile_features(cumadh_sculpt PUBLIC cxx_std_20)
cumadh_set_warnings(cumadh_sculpt)
cumadh_set_deterministic_fp(cumadh_sculpt)
