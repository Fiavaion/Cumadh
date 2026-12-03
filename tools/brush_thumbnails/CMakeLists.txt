# cumadh_brush_thumbnails: the brush thumbnails of the Sculpt Tools and Paint Tools trays
# (UI overhaul S4), drawn with Cumadh's own sculpt and paint code and committed under
# assets/brush_thumbnails (assets/README.md). Qt- and Vulkan-free: it writes its PNGs
# through cumadh_io.
add_executable(cumadh_brush_thumbnails
  main.cpp
  paint_thumbnails.cpp
  paint_thumbnails.h
  sculpt_thumbnails.cpp
  sculpt_thumbnails.h
  thumbnail_render.cpp
  thumbnail_render.h
  thumbnail_strokes.h)
target_link_libraries(cumadh_brush_thumbnails PRIVATE cumadh_core cumadh_sculpt cumadh_paint cumadh_io)
target_compile_definitions(cumadh_brush_thumbnails PRIVATE CUMADH_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
cumadh_set_warnings(cumadh_brush_thumbnails)
cumadh_set_deterministic_fp(cumadh_brush_thumbnails)

# The committed thumbnails are what the generator draws now (within its tolerance), so a
# change to a brush, the stroke code or the renderer that alters a picture fails here until
# the images are regenerated and reviewed. Not labelled gpu: it runs on the CPU, in CI too.
add_test(NAME cumadh_brush_thumbnails_check COMMAND cumadh_brush_thumbnails --check)
set_tests_properties(cumadh_brush_thumbnails_check PROPERTIES TIMEOUT 120)
