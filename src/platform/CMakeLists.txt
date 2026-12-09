# cumadh_platform: the only place OS-specific code may live (CLAUDE.md).
# Each interface header has one implementation file per OS family.
if(WIN32)
  set(crash_handler_source crash_handler_windows.cpp)
  set(file_sync_source file_sync_windows.cpp)
  set(tablet_api_source tablet_api_windows.cpp)
  set(process_memory_source process_memory_windows.cpp)
  set(timer_resolution_source timer_resolution_windows.cpp)
else()
  set(crash_handler_source crash_handler_posix.cpp)
  set(file_sync_source file_sync_posix.cpp)
  set(tablet_api_source tablet_api_posix.cpp)
  set(timer_resolution_source timer_resolution_posix.cpp)
  if(APPLE)
    set(process_memory_source process_memory_macos.cpp)
  else()
    set(process_memory_source process_memory_linux.cpp)
  endif()
endif()
if(APPLE)
  set(vulkan_environment_source vulkan_environment_apple.cpp)
  set(viewport_surface_source viewport_surface_apple.mm)
else()
  set(vulkan_environment_source vulkan_environment_other.cpp)
  set(viewport_surface_source viewport_surface_other.cpp)
endif()

add_library(cumadh_platform STATIC
  crash_files.h
  crash_files.cpp
  crash_handler.h
  ${crash_handler_source}
  file_sync.h
  ${file_sync_source}
  process_memory.h
  ${process_memory_source}
  timer_resolution.h
  ${timer_resolution_source}
  vulkan_environment.h
  ${vulkan_environment_source})

target_include_directories(cumadh_platform PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cumadh_platform PUBLIC cxx_std_20)
cumadh_set_warnings(cumadh_platform)
if(WIN32)
  # MiniDumpWriteDump (crash_handler_windows.cpp): dbghelp is part of Windows and its import
  # library part of the Windows SDK, so no new dependency (ADR-028).
  target_link_libraries(cumadh_platform PRIVATE dbghelp)
  # timeBeginPeriod (timer_resolution_windows.cpp, ADR-032): winmm is part of Windows too.
  target_link_libraries(cumadh_platform PRIVATE winmm)
endif()

# cumadh_platform_gui: OS-specific code that works through Qt's platform integration (on
# Windows, Qt's native interface for the tablet API). Its headers are Qt-free; only the
# application links it, so cumadh_platform itself stays headless (PRD D4).
add_library(cumadh_platform_gui STATIC
  tablet_api.h
  tablet_api_common.cpp
  ${tablet_api_source}
  viewport_surface.h
  ${viewport_surface_source})

target_include_directories(cumadh_platform_gui PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cumadh_platform_gui PUBLIC cxx_std_20)
target_link_libraries(cumadh_platform_gui PUBLIC Vulkan::Headers PRIVATE Qt6::Gui Qt6::GuiPrivate)
cumadh_set_warnings(cumadh_platform_gui)
if(APPLE)
  # The viewport's own CAMetalLayer (viewport_surface.h, ADR-036). AppKit and QuartzCore are
  # part of macOS, so no new dependency.
  set_source_files_properties(viewport_surface_apple.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(cumadh_platform_gui PRIVATE "-framework AppKit" "-framework QuartzCore")
endif()
