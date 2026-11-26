# cumadh_paint: the texture-paint engine's Qt- and Vulkan-free half (PRD M4, ADR-019): paint
# channels and their layer stacks, tiled UDIM textures, blend modes and compositing, the
# dab-to-texel rasteriser with seam padding, the paint operators (ops/), paint strokes and
# their undo records, and layers to and from images. Reuses the sculpt stroke pipeline
# (sampler, falloff, stamps, stencils). Must never link Qt, Vulkan or an image codec
# (PRD D4, ADR-015); the top-level CMakeLists.txt checks it.
add_library(cumadh_paint STATIC
  blend_mode.h
  blend_mode.cpp
  channel.h
  channel.cpp
  channel_stack.h
  channel_stack.cpp
  dab_texels.h
  dab_texels.cpp
  face_gather.h
  face_gather.cpp
  gpu_paint_pass.h
  gpu_paint_pass.cpp
  gpu_paint_stroke.h
  gpu_paint_stroke.cpp
  gpu_budget.h
  gpu_tile_cache.h
  gpu_tile_cache.cpp
  gpu_work.h
  gpu_work.cpp
  ops/paint_op.h
  ops/paint_op.cpp
  ops/airbrush_op.h
  ops/clone_op.h
  ops/clone_op.cpp
  ops/dry_brush_op.h
  ops/dry_brush_op.cpp
  ops/eraser_op.h
  ops/paint_brush_op.h
  ops/projection_op.h
  ops/projection_op.cpp
  paint_delta.h
  paint_delta.cpp
  paint_layer_commands.h
  paint_layer_commands.cpp
  paint_persistence.h
  paint_persistence.cpp
  paint_settings.h
  paint_settings.cpp
  paint_stroke.h
  paint_stroke.cpp
  projection_image.h
  projection_image.cpp
  texture_format.h
  texture_format.cpp
  tile.h
  tile.cpp
  tiled_texture.h
  tiled_texture.cpp
  uv_coverage.h
  uv_coverage.cpp
  uv_raster.h
  uv_raster.cpp)

target_link_libraries(cumadh_paint PUBLIC cumadh_core cumadh_sculpt)
target_compile_features(cumadh_paint PUBLIC cxx_std_20)
cumadh_set_warnings(cumadh_paint)
cumadh_set_deterministic_fp(cumadh_paint)
