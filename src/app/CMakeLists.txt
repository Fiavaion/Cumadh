# cumadh_recovery: sessions, autosave folders and crash recovery on disk (recovery.h, ADR-028).
# Qt Core only, so its unit tests (tests/app, cumadh_app_tests) need no window.
add_library(cumadh_recovery STATIC
  recovery.h
  recovery.cpp)
target_include_directories(cumadh_recovery PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cumadh_recovery PUBLIC cxx_std_20)
target_link_libraries(cumadh_recovery PUBLIC Qt6::Core PRIVATE spdlog::spdlog)
cumadh_set_warnings(cumadh_recovery)

# cumadh_help: the parts of the in-app help that need no main window (ADR-030): finding the user
# guide, its window, and the tutorial's step rules. A library so that cumadh_app_tests
# (tests/app) can test them without the whole application.
add_library(cumadh_help STATIC
  help/docs_locator.h
  help/docs_locator.cpp
  help/help_browser.h
  help/help_browser.cpp
  help/tutorial_steps.h
  help/tutorial_steps.cpp)
set_target_properties(cumadh_help PROPERTIES AUTOMOC ON)
target_include_directories(cumadh_help PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cumadh_help PUBLIC Qt6::Widgets)
# The source tree's guide, for a build run in place (help/docs_locator.h).
target_compile_definitions(cumadh_help PRIVATE CUMADH_SOURCE_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs/user")
cumadh_set_warnings(cumadh_help)

# cumadh_ui_settings: the interface settings that need no main window (PRD M6 preferences):
# the colour theme (colour_theme.h), length units and the fields that show lengths
# (length_units.h, length_spin_box.h), WCAG contrast (colour_contrast.h), keeping windows on
# a screen (window_placement.h) and the remembered view modes (view_settings.h, ADR-035). A library
# so that cumadh_app_tests (tests/app) can test them.
add_library(cumadh_ui_settings STATIC
  colour_contrast.h
  colour_contrast.cpp
  colour_theme.h
  colour_theme.cpp
  length_units.h
  length_units.cpp
  length_spin_box.h
  length_spin_box.cpp
  view_settings.h
  view_settings.cpp
  window_placement.h
  window_placement.cpp)
set_target_properties(cumadh_ui_settings PROPERTIES AUTOMOC ON)
target_include_directories(cumadh_ui_settings PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cumadh_ui_settings PUBLIC Qt6::Widgets)
cumadh_set_warnings(cumadh_ui_settings)

# cumadh: the Qt application, the only layer that uses Qt. Vulkan is reached through Qt's
# QVulkanInstance, which loads the Vulkan loader at run time and gives the viewport its
# window surface; the renderer (cumadh_render, cumadh_gpu) fetches its function pointers from
# there, so nothing links the loader. The viewport renders on its own thread (ADR-006).
add_executable(cumadh
  main.cpp
  alpha_list.h
  alpha_list.cpp
  library_popup.h
  library_popup.cpp
  library_view.h
  library_view.cpp
  command_search.h
  command_search.cpp
  main_window_quick.cpp
    main_window_status.cpp
  quick_popup.h
  quick_popup.cpp
  quick_command_checks.h
  quick_command_checks.cpp
  alpha_shelf.h
  alpha_shelf.cpp
  app_settings.h
  autosave_controller.h
  autosave_controller.cpp
  main_window_recovery.cpp
  recovery_checks.h
  recovery_checks.cpp
  recovery_cli.h
  recovery_cli.cpp
  recovery_dialog.h
  recovery_dialog.cpp
  smoke_autosave.h
  smoke_autosave.cpp
  auto_uv_dialog.h
  auto_uv_dialog.cpp
  background_job.h
  background_job.cpp
  displacement_import_controller.h
  displacement_import_controller.cpp
  displacement_import_dialog.h
  displacement_import_dialog.cpp
  export_controller.h
  export_controller.cpp
  extract_maps_controller.h
  extract_maps_controller.cpp
  extract_maps_dialog.h
  extract_maps_dialog.cpp
  main_window_project.cpp
  project_controller.h
  project_controller.cpp
  remesh_controller.h
  remesh_controller.cpp
  remesh_dialog.h
  remesh_dialog.cpp
  guide_controller.h
  guide_controller.cpp
  guide_stroke_job.h
  guide_stroke_job.cpp
  main_window_guides.cpp
  help/hotkey_sheet.h
  help/hotkey_sheet.cpp
  help/tutorial_controller.h
  help/tutorial_controller.cpp
  help/tutorial_dock.h
  help/tutorial_dock.cpp
  main_window_help.cpp
  smoke_tutorial.h
  smoke_tutorial.cpp
  smoke_guides.h
  smoke_guides.cpp
  brush_presets.h
  brush_presets.cpp
  check_box_checks.h
  check_box_checks.cpp
  check_indicator.h
  check_indicator.cpp
  colour_button.h
  colour_button.cpp
  lighting_controller.h
  lighting_controller.cpp
  lights_dock.h
  lights_dock.cpp
  view_modes_controller.h
  view_modes_controller.cpp
  viewport_filters_dock.h
  viewport_filters_dock.cpp
  main_window_view_modes.cpp
  main_window_alphas.cpp
  main_window_layout.cpp
  layout_presets.h
  layout_presets.cpp
  main_window_materials.cpp
  main_window_paint.cpp
  main_window_uv.cpp
  paint_controller.h
  paint_controller.cpp
  paint_layers_dock.h
  paint_layers_dock.cpp
  paint_stroke_job.h
  paint_stroke_job.cpp
  paint_textures.h
  paint_textures.cpp
  paint_textures_gpu.cpp
  paint_tools_dock.h
  paint_tools_dock.cpp
  channel_setup_dialog.h
  channel_setup_dialog.cpp
  material_controller.h
  material_controller.cpp
  material_dock.h
  material_dock.cpp
  preset_dock.h
  preset_dock.cpp
  properties_dock.h
  properties_dock.cpp
  properties/brush_section.h
  properties/brush_section.cpp
  properties/collapsible_section.h
  properties/collapsible_section.cpp
  properties/falloff_section.h
  properties/falloff_section.cpp
  properties/stamp_section.h
  properties/stamp_section.cpp
  properties/stencil_section.h
  properties/stencil_section.cpp
  properties/stroke_section.h
  properties/stroke_section.cpp
  smoke_stamps.h
  smoke_stamps.cpp
  smoke_stamps_library.cpp
  stamp_dock.h
  stamp_dock.cpp
  stencil_controller.h
  stencil_controller.cpp
  stencil_dock.h
  stencil_dock.cpp
  bench_layers.h
  bench_layers.cpp
  bench_pacing.h
  bench_pacing.cpp
  bench_pen.h
  bench_pen.cpp
  bench_paint.h
  bench_paint.cpp
  bench_render.h
  bench_render.cpp
  bench_stroke.h
  bench_stroke.cpp
  brush_dock.h
  brush_dock.cpp
  curve_editor.h
  curve_editor.cpp
  curve_editor_checks.h
  curve_editor_checks.cpp
  dock_checks.h
  dock_checks.cpp
  dock_panels.h
  dock_panels.cpp
  freeze_controller.h
  freeze_controller.cpp
  golden_brushes.h
  golden_brushes.cpp
  golden_image.h
  golden_image.cpp
  main_window.h
  main_window.cpp
  objects_dock.h
  objects_dock.cpp
  camera_dock.h
  camera_dock.cpp
  hotkeys.h
  hotkeys.cpp
  hotkey_focus_checks.h
  hotkey_focus_checks.cpp
  import_options_dialog.h
  import_options_dialog.cpp
  item_delegate.h
  layout_checks.h
  layout_checks.cpp
  painting_layout_checks.h
  painting_layout_checks.cpp
  status_checks.h
  status_checks.cpp
  tool_tile.h
  tool_tile.cpp
  tray_layout.h
  tray_layout.cpp
  item_delegate.cpp
  level_controller.h
  level_controller.cpp
  level_history.cpp
  layer_controller.h
  layer_controller.cpp
  layers_dock.h
  layers_dock.cpp
  preferences/app_preferences.h
  preferences/app_preferences.cpp
  preferences/hotkey_page.h
  preferences/hotkey_page.cpp
  preferences/navigation_text.h
  preferences/navigation_text.cpp
  preferences/preferences_dialog.h
  preferences/preferences_dialog.cpp
  preferences/shortcut_capture_dialog.h
  preferences/shortcut_capture_dialog.cpp
  shell_layout_checks.h
  shell_layout_checks.cpp
  panel_checks.h
  panel_checks.cpp
  dialog_fit_checks.h
  dialog_fit_checks.cpp
  pressure_graph.h
  pressure_graph.cpp
  qt_paths.h
  scroll_focus.h
  scroll_focus.cpp
  smoke_freeze.h
  smoke_freeze.cpp
  smoke_remesh.h
  smoke_remesh.cpp
  smoke_concurrency.h
  smoke_concurrency.cpp
  smoke_dirty_upload.h
  smoke_dirty_upload.cpp
  smoke_layers.h
  smoke_layers.cpp
  smoke_multires.h
  smoke_multires.cpp
  smoke_nav.h
  smoke_render_thread.h
  smoke_render_thread.cpp
  smoke_nav.cpp
  smoke_nav_panels.cpp
  smoke_pbr.h
  smoke_pbr.cpp
  smoke_pbr_view_modes.cpp
  smoke_paint.h
  smoke_paint.cpp
  smoke_gpu_paint.h
  smoke_gpu_paint.cpp
  smoke_gpu_paint_cases.cpp
  smoke_gpu_paint_fallback.cpp
  smoke_paint_project.cpp
  smoke_project.h
  smoke_project.cpp
  smoke_project_checks.h
  smoke_project_checks.cpp
  smoke_project_import.cpp
  smoke_tablet.h
  smoke_tablet.cpp
  smoke_cli.h
  smoke_cli.cpp
  smoke_runs.h
  smoke_runs.cpp
  smoke_test.h
  smoke_test.cpp
  smoke_ui_checks.h
  smoke_ui_checks.cpp
  smoke_uv.h
  smoke_uv.cpp
  smoke_workflow.h
  smoke_workflow.cpp
  status_bar.h
  status_bar.cpp
  stroke_controller.h
  symmetry_controller.h
  symmetry_controller.cpp
  symmetry_panel.h
  symmetry_panel.cpp
  stroke_controller.cpp
  tablet_dock.h
  tablet_dock.cpp
  uv_controller.h
  uv_controller.cpp
  uv_layout_dock.h
  uv_layout_dock.cpp
  vulkan_validation.h
  vulkan_validation.cpp
  widget_keys.h
  widget_keys.cpp
  viewport/frame_pacer.h
  viewport/frame_pacer.cpp
  viewport/pointer_input.h
  viewport/pointer_input.cpp
  viewport/render_thread.h
  viewport/render_thread.cpp
  viewport/render_thread_paint.cpp
  viewport/render_thread_readback.cpp
  viewport/render_thread_stats.cpp
  viewport/render_thread_textures.cpp
  viewport/viewport_navigator.h
  viewport/viewport_navigator.cpp
  viewport/vulkan_viewport.h
  viewport/vulkan_viewport.cpp)

set_target_properties(cumadh PROPERTIES
  AUTOMOC ON
  WIN32_EXECUTABLE ON) # no console window on Windows; smoke output still reaches pipes

target_compile_definitions(cumadh PRIVATE CUMADH_VERSION="${PROJECT_VERSION}")
# The default stamp and stencil libraries (MUDBOX_PARITY §5): copied next to the
# executable after every build (assets/), with the source tree's as the fallback for a
# build run in place (app/alpha_shelf.h defaultAssetsDirectory).
target_compile_definitions(cumadh PRIVATE CUMADH_SOURCE_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
add_custom_command(TARGET cumadh POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:cumadh>/assets"
  VERBATIM)
# The user guide (ADR-030), beside the executable as the installed layouts have it
# (app/help/docs_locator.h), so the build tree shows the same pages as an installed copy.
add_custom_command(TARGET cumadh POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/docs/user" "$<TARGET_FILE_DIR:cumadh>/docs"
  VERBATIM)
# Qt6::GuiPrivate gives smoke_tablet.cpp QWindowSystemInterface, the entry point Qt's
# platform plugins use for input: Qt has no public way to inject tablet events.
target_link_libraries(cumadh PRIVATE
  cumadh_core cumadh_sculpt cumadh_paint cumadh_bake cumadh_remesh cumadh_uv cumadh_io cumadh_render cumadh_platform cumadh_platform_gui
  cumadh_recovery cumadh_help cumadh_ui_settings
  Qt6::Gui Qt6::GuiPrivate Qt6::Widgets Vulkan::Headers)
cumadh_set_warnings(cumadh)
if(WIN32)
  # The icon and the version resource, with the project version filled in.
  configure_file(cumadh.rc.in "${CMAKE_CURRENT_BINARY_DIR}/cumadh.rc" @ONLY)
  target_sources(cumadh PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/cumadh.rc")
endif()

# Interface translations (PRD §5: strings externalised from M1; English + Irish).
# Build target `update_translations` runs lupdate to refresh the .ts files from tr()
# calls; the build runs lrelease and embeds the .qm files under :/i18n.
qt_add_translations(TARGETS cumadh
  SOURCE_TARGETS cumadh cumadh_help cumadh_ui_settings # their strings are shown in cumadh, which holds the .qm files
  TS_FILES
    "${PROJECT_SOURCE_DIR}/translations/cumadh_en.ts"
    "${PROJECT_SOURCE_DIR}/translations/cumadh_ga.ts"
  RESOURCE_PREFIX /i18n
  LUPDATE_OPTIONS -locations none) # no line numbers: code edits do not churn the .ts files

# Windows build tree: copy the DLLs cumadh.exe needs next to it (vcpkg's applocal step
# does this only for vcpkg-built libraries, not for a prebuilt Qt), then the platform
# and style plugins, which Qt looks for relative to Qt6Core.dll. macOS and Linux find
# libraries and plugins through RPATH and Qt's install prefix.
# Installed copies: cmake/CumadhInstall.cmake.
if(WIN32)
  add_custom_command(TARGET cumadh POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_RUNTIME_DLLS:cumadh> "$<TARGET_FILE_DIR:cumadh>"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:cumadh>/platforms" "$<TARGET_FILE_DIR:cumadh>/styles"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>" "$<TARGET_FILE_DIR:cumadh>/platforms/"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:Qt6::QModernWindowsStylePlugin>" "$<TARGET_FILE_DIR:cumadh>/styles/"
    COMMAND_EXPAND_LISTS
    VERBATIM)
endif()
