# cumadh_headless: every test of the Qt- and Vulkan-free layers in one executable.
# It links only headless targets; the configure step (cumadh_assert_no_qt_or_vulkan) and
# the import check below prove it (ARCHITECTURE §1).
add_executable(cumadh_headless
  bake/bake_job_test.cpp
  bake/bake_maps_test.cpp
  bake/bake_test_meshes.h
  bake/bake_test_meshes.cpp
  bake/displacement_layer_test.cpp
  bake/mikk_tangents_test.cpp
  bake/tangent_space_test.cpp
  bake/target_surface_test.cpp
  bake/uv_raster_test.cpp
  bake/vdm_reference.h
  bake/vdm_reference.cpp
  bake/vdm_reference_test.cpp
  core/bvh/bvh_test_meshes.h
  core/bvh/level_bvh_test.cpp
  core/bvh/vertex_patch_test.cpp
  core/image/image_cache_test.cpp
  core/image/image_test.cpp
  core/image/udim_test.cpp
  core/material/material_test.cpp
  core/math/run_catching_test.cpp
  core/math/stats_test.cpp
  core/math/vec_test.cpp
  core/math/worker_pool_test.cpp
  core/mesh/adjacency_test.cpp
  core/mesh/display_topology_test.cpp
  core/mesh/freeze_mask_test.cpp
  core/mesh/primitives_test.cpp
  core/mesh/topological_mirror_test.cpp
  core/mesh/mirror_test_meshes.h
  core/input/hotkey_map_test.cpp
  core/input/navigation_controller_test.cpp
  core/input/navigation_scheme_test.cpp
  core/input/pointer_input_test.cpp
  core/json/json_test.cpp
  core/multires/guide_curves_test.cpp
  core/multires/multires_mesh_test.cpp
  core/multires/sculpt_layers_test.cpp
  core/multires/partial_resmooth_test.cpp
  core/multires/subdivision_test.cpp
  core/multires/tangent_frame_test.cpp
  core/scene/camera_test.cpp
  core/scene/navigation_test.cpp
  core/scene/scene_test.cpp
  core/undo/freeze_commands_test.cpp
  core/undo/layer_commands_test.cpp
  core/undo/level_commands_test.cpp
  core/undo/stroke_delta_test.cpp
  core/undo/undo_bit_exact_test.cpp
  core/undo/undo_stack_test.cpp
  core/undo/undo_test_support.h
  io/environment_asset_test.cpp
  io/export_test.cpp
  io/fbx_test.cpp
  io/image_io_test.cpp
  io/image_tiles_test.cpp
  io/import_test.cpp
  io/obj_test.cpp
  io/ply_test.cpp
  io/project_file_support.h
  io/project_guides_test.cpp
  io/project_limits_test.cpp
  io/project_migrate_test.cpp
  io/project_snapshot_test.cpp
  io/project_test.cpp
  io/project_test_support.h
  io/project_uv_test.cpp
  io/starter_library_test.cpp
  io/stl_test.cpp
  io/temp_file.h
  io/udim_test.cpp
  paint/blend_mode_test.cpp
  paint/channel_stack_test.cpp
  paint/dab_texels_test.cpp
  paint/gpu_budget_test.cpp
  paint/gpu_paint_test.cpp
  paint/paint_brush_test.cpp
  paint/paint_layer_commands_test.cpp
  paint/paint_persistence_test.cpp
  paint/paint_test_support.h
  paint/paint_undo_test.cpp
  platform/crash_files_test.cpp
  platform/file_sync_test.cpp
  platform/timer_resolution_test.cpp
  remesh/cage_fit_test.cpp
  remesh/decimate_test.cpp
  remesh/degenerate_input_test.cpp
  remesh/guide_remesh_test.cpp
  remesh/quad_remesh_test.cpp
  remesh/remesh_head_test.cpp
  remesh/remesh_density_test.cpp
  remesh/remesh_options_test.cpp
  remesh/remesh_pieces_test.cpp
  remesh/remesh_quality.h
  remesh/remesh_quality.cpp
  remesh/remesh_render.h
  remesh/remesh_render.cpp
  remesh/remesh_starters_test.cpp
  remesh/remesh_test_meshes.h
  remesh/remesh_test_meshes.cpp
  remesh/remesh_test_support.h
  remesh/remesh_uv_test.cpp
  remesh/reproject_test.cpp
  sculpt/alpha_library_test.cpp
  sculpt/alpha_stroke_test.cpp
  sculpt/alpha_symmetry_test.cpp
  sculpt/alpha_test_support.h
  sculpt/brush_golden_test.cpp
  sculpt/brush_library_test.cpp
  sculpt/brush_ops_test.cpp
  sculpt/brush_preset_test.cpp
  sculpt/falloff_curve_test.cpp
  sculpt/freeze_test.cpp
  sculpt/library_test_support.h
  sculpt/sculpt_test_support.h
  sculpt/stamp_golden_test.cpp
  sculpt/stamp_test.cpp
  sculpt/stencil_test.cpp
  sculpt/stroke_engine_test.cpp
  sculpt/stroke_golden_test.cpp
  sculpt/stroke_sampler_test.cpp
  sculpt/stroke_test_support.h
  sculpt/stroke_worker_jobs_test.cpp
  sculpt/stroke_worker_test.cpp
  sculpt/symmetry_golden_test.cpp
  sculpt/symmetry_test.cpp
  uv/few_seams_test.cpp
  uv/unwrap_test.cpp
  uv/uv_commands_test.cpp
  uv/uv_test_support.h)

target_include_directories(cumadh_headless PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}") # test_printers.h
# cumadh_ufbx: the FBX export test reads materials and texture paths through ufbx directly.
# cumadh_xatlas: the Auto UV tests compare with stock xatlas's default unwrap.
# cumadh_platform: the file flush and crash file tests (platform/file_sync.h, crash_files.h).
target_link_libraries(cumadh_headless PRIVATE cumadh_core cumadh_sculpt cumadh_bake cumadh_remesh cumadh_paint cumadh_uv cumadh_io cumadh_ufbx
  cumadh_xatlas cumadh_platform Catch2::Catch2WithMain)
# The golden fixtures (PRD §7), read by the tests and rewritten only by tools/regen_golden.py.
target_compile_definitions(cumadh_headless PRIVATE CUMADH_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
# The default stamp and stencil libraries (tools/gen_stamps.py), which the library tests load.
target_compile_definitions(cumadh_headless PRIVATE CUMADH_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
cumadh_set_warnings(cumadh_headless)

include(Catch)
# PRE_TEST: discover at ctest time, after the build has copied any runtime DLLs.
# The timer tests time real waits against a tolerance that assumes a free core, so they run
# alone and not beside the rest of a parallel run (TD-080).
catch_discover_tests(cumadh_headless TEST_SPEC "~[timer-resolution]" DISCOVERY_MODE PRE_TEST)
catch_discover_tests(cumadh_headless TEST_SPEC "[timer-resolution]" DISCOVERY_MODE PRE_TEST
  PROPERTIES RUN_SERIAL TRUE)
# The degenerate-input remesh tests are hidden from discovery ([.]) and run here with a
# timeout: a regression there splits edges without end, and must fail, not hang the suite
# (tests/remesh/degenerate_input_test.cpp). They take well under a second when correct.
add_test(NAME cumadh_remesh_degenerate_input COMMAND cumadh_headless "[degenerate]")
set_tests_properties(cumadh_remesh_degenerate_input PROPERTIES TIMEOUT 60)

# Inspect the linked binary itself: its import table must name no Qt or Vulkan library.
# `expected` is a library every C++ program imports, which proves the tool really read
# the import table (an empty listing would otherwise pass).
if(MSVC)
  cmake_path(GET CMAKE_LINKER PARENT_PATH msvc_bin_dir)
  set(import_tool "${msvc_bin_dir}/dumpbin.exe")
  set(import_tool_arg "/dependents")
  set(expected_import "vcruntime140")
elseif(APPLE)
  find_program(CUMADH_OTOOL otool REQUIRED)
  set(import_tool "${CUMADH_OTOOL}")
  set(import_tool_arg "-L")
  set(expected_import "libc\\+\\+")
else()
  set(import_tool "${CMAKE_OBJDUMP}")
  set(import_tool_arg "-p")
  set(expected_import "libstdc\\+\\+")
endif()

add_test(NAME cumadh_headless_imports_no_qt_or_vulkan
  COMMAND "${CMAKE_COMMAND}"
    "-DBINARY=$<TARGET_FILE:cumadh_headless>"
    "-DTOOL=${import_tool}"
    "-DTOOL_ARG=${import_tool_arg}"
    "-DEXPECTED=${expected_import}"
    -P "${PROJECT_SOURCE_DIR}/cmake/CheckNoQtOrVulkanImports.cmake")

# The sources of the core and the engines include no Qt, Vulkan or image codec header
# (OpenImageIO stays in src/io/image, ADR-015). The link graph above cannot show this.
add_test(NAME cumadh_headless_sources_include_no_qt_vulkan_or_codecs
  COMMAND "${CMAKE_COMMAND}"
    "-DDIRS=${PROJECT_SOURCE_DIR}/src/core;${PROJECT_SOURCE_DIR}/src/sculpt;${PROJECT_SOURCE_DIR}/src/bake;${PROJECT_SOURCE_DIR}/src/remesh;${PROJECT_SOURCE_DIR}/src/paint;${PROJECT_SOURCE_DIR}/src/uv;${PROJECT_SOURCE_DIR}/third_party/xatlas"
    -P "${PROJECT_SOURCE_DIR}/cmake/CheckHeadlessIncludes.cmake")

# The UDIM numbering has one home, core/image/udim.h, which io, bake, paint and render use.
add_test(NAME cumadh_udim_numbering_has_one_home
  COMMAND "${CMAKE_COMMAND}" "-DSRC=${PROJECT_SOURCE_DIR}/src" -P "${PROJECT_SOURCE_DIR}/cmake/CheckUdimHome.cmake")

# ADR-020: the zip library (minizip-ng) is included by src/io/project/zip_archive.cpp
# alone, in every layer, the app included.
add_test(NAME cumadh_sources_include_zip_library_only_in_zip_archive
  COMMAND "${CMAKE_COMMAND}"
    "-DDIRS=${PROJECT_SOURCE_DIR}/src;${PROJECT_SOURCE_DIR}/tests"
    "-DPATTERN=mz[_.]|minizip|zip[.]h|unzip[.]h"
    "-DWHAT=the zip library (ADR-020: only src/io/project/zip_archive.cpp)"
    "-DALLOW=zip_archive.cpp"
    -P "${PROJECT_SOURCE_DIR}/cmake/CheckHeadlessIncludes.cmake")

# The FBX export imported in Blender (ADR-021): cumadh_fbx_export_sample writes a known
# scene, Blender imports it and tests/io/blender_fbx_check.py compares counts, positions,
# UVs, the material and its textures. Skipped where Blender is not installed. Label
# `blender`: CI has no Blender.
add_executable(cumadh_fbx_export_sample io/fbx_export_sample.cpp)
target_link_libraries(cumadh_fbx_export_sample PRIVATE cumadh_core cumadh_paint cumadh_io)
cumadh_set_warnings(cumadh_fbx_export_sample)
# Any installed Blender version (the folder is named "Blender <version>"), newest first.
file(GLOB cumadh_blender_dirs LIST_DIRECTORIES true
  "C:/Program Files/Blender Foundation/Blender*" "D:/Program Files/Blender Foundation/Blender*")
list(SORT cumadh_blender_dirs COMPARE NATURAL ORDER DESCENDING)
find_program(CUMADH_BLENDER NAMES blender blender.exe
  HINTS ${cumadh_blender_dirs} "/Applications/Blender.app/Contents/MacOS"
  DOC "Blender, for the FBX import check (optional)")
add_test(NAME cumadh_fbx_export_imports_in_blender
  COMMAND "${CMAKE_COMMAND}"
    "-DSAMPLE=$<TARGET_FILE:cumadh_fbx_export_sample>"
    "-DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/io/blender_fbx_check.py"
    "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/fbx_blender_check"
    "-DBLENDER=${CUMADH_BLENDER}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/io/blender_fbx_check.cmake")
set_tests_properties(cumadh_fbx_export_imports_in_blender PROPERTIES
  LABELS blender TIMEOUT 300 SKIP_REGULAR_EXPRESSION "Blender not found")

# cumadh_multires_bench: the process's real memory against the multires estimate (PRD M2,
# "subdivide a 10 k-quad base to level 6 ... within 10 %"). The full run is by hand in
# a release build (docs/STATUS.md); ctest only checks that three levels run end to end.
# Label `bench`: excluded from CI.
add_executable(cumadh_multires_bench bench/multires_bench.cpp)
target_link_libraries(cumadh_multires_bench PRIVATE cumadh_core cumadh_platform)
cumadh_set_warnings(cumadh_multires_bench)
add_test(NAME cumadh_multires_bench_small COMMAND cumadh_multires_bench --levels 3)
set_tests_properties(cumadh_multires_bench_small PROPERTIES LABELS bench TIMEOUT 300)

# cumadh_vdm_assets: writes the vector displacement validation assets (PRD M4 must) for
# tools/vdm_validate.py, which applies them in Blender (Cycles) and Arnold. ctest only
# checks that a small set is written; the validator runs the full size.
add_executable(cumadh_vdm_assets
  bake/vdm_assets_main.cpp
  bake/bake_test_meshes.h
  bake/bake_test_meshes.cpp
  bake/vdm_reference.h
  bake/vdm_reference.cpp)
target_include_directories(cumadh_vdm_assets PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/bake")
target_link_libraries(cumadh_vdm_assets PRIVATE cumadh_core cumadh_bake cumadh_io)
cumadh_set_warnings(cumadh_vdm_assets)
add_test(NAME cumadh_vdm_assets_small COMMAND cumadh_vdm_assets "${CMAKE_CURRENT_BINARY_DIR}/vdm_assets_small" 2 128)
# cumadh_paint_bench: the CPU part of PRD M4's "8 k paint stroke latency <= 32 ms" (ADR-019):
# an 8 k UDIM tile on a 1 M-face UV-mapped plane, 200-dab strokes, per-dab and per-batch
# milliseconds. The full run is by hand in a release build (docs/STATUS.md); ctest runs a
# small scene end to end. Label `bench`: excluded from CI.
add_executable(cumadh_paint_bench bench/paint_bench.cpp)
target_link_libraries(cumadh_paint_bench PRIVATE cumadh_core cumadh_sculpt cumadh_paint)
cumadh_set_warnings(cumadh_paint_bench)
add_test(NAME cumadh_paint_bench_small
  COMMAND cumadh_paint_bench --side 1024 --quads 100 --strokes 1 --samples 20)
set_tests_properties(cumadh_paint_bench_small PROPERTIES LABELS bench TIMEOUT 300)

# cumadh_remesh_bench: PRD M5's "Remesh of a 2 M-tri scan to 20 k quads completes < 30 s;
# output >= 98 % quads; no non-manifold edges" (ADR-024) on the generated scan. The full
# run is by hand in a release build (docs/STATUS.md); ctest runs a small mesh end to end
# and fails on the quad share or a non-manifold edge. Label `bench`: excluded from CI.
add_executable(cumadh_remesh_bench
  bench/remesh_bench.cpp
  remesh/remesh_test_meshes.h
  remesh/remesh_test_meshes.cpp)
target_include_directories(cumadh_remesh_bench PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/remesh")
target_link_libraries(cumadh_remesh_bench PRIVATE cumadh_core cumadh_bake cumadh_remesh cumadh_platform)
cumadh_set_warnings(cumadh_remesh_bench)
add_test(NAME cumadh_remesh_bench_small COMMAND cumadh_remesh_bench --triangles 50000 --faces 2000)
set_tests_properties(cumadh_remesh_bench_small PROPERTIES LABELS bench TIMEOUT 300)
# The must itself, at its own size (TD-022): the bench exits non-zero past 30 s, under 98 %
# quads or on a non-manifold edge. Release only (a debug build takes minutes): ctest runs it
# when given the Release configuration, as the windows-msvc-release test preset does. Alone on
# the machine, since QuadriFlow slows down badly beside other busy threads (TD-075).
add_test(NAME cumadh_remesh_bench_must CONFIGURATIONS Release
  COMMAND cumadh_remesh_bench --triangles 2000000 --faces 20000)
set_tests_properties(cumadh_remesh_bench_must PROPERTIES LABELS bench TIMEOUT 300 RUN_SERIAL TRUE)

# cumadh_remesh_quality: the remesh rework's measuring tool (docs/design/remesh-rework.md R1):
# remeshes the starters as a user would and prints the §2 measures (distance both ways, volume,
# spikes, folds, flipped faces, the cage, quads, singularities, guide alignment), writes a CSV
# and pictures, and exits non-zero past a target. The full set (--all) is by hand in a release
# build; ctest runs one small case end to end without failing on the targets. Label `bench`:
# excluded from CI.
add_executable(cumadh_remesh_quality
  bench/remesh_quality.cpp
  remesh/remesh_quality.h
  remesh/remesh_quality.cpp
  remesh/remesh_render.h
  remesh/remesh_render.cpp
  remesh/remesh_test_support.h)
target_include_directories(cumadh_remesh_quality PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/remesh")
target_link_libraries(cumadh_remesh_quality PRIVATE cumadh_core cumadh_bake cumadh_remesh cumadh_io)
target_compile_definitions(cumadh_remesh_quality PRIVATE CUMADH_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
cumadh_set_warnings(cumadh_remesh_quality)
add_test(NAME cumadh_remesh_quality_small
  COMMAND cumadh_remesh_quality --case head-plain --quick --no-pictures --no-fail)
set_tests_properties(cumadh_remesh_quality_small PROPERTIES LABELS bench TIMEOUT 600)

# cumadh_render_tests: CPU-side tests of the renderer's module. It links Vulkan headers
# (through cumadh_render) but never calls Vulkan, so it runs without a GPU.
add_executable(cumadh_render_tests
  render/display_vertices_test.cpp
  render/ibl_test.cpp
  render/matcap_test.cpp
  render/texture_data_test.cpp)
target_include_directories(cumadh_render_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cumadh_render_tests PRIVATE cumadh_render cumadh_bake Catch2::Catch2WithMain)
cumadh_set_warnings(cumadh_render_tests)
catch_discover_tests(cumadh_render_tests DISCOVERY_MODE PRE_TEST)

add_subdirectory(app)
