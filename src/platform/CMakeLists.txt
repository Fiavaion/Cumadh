# cre_platform: the only place OS-specific code may live (CLAUDE.md).
# Each interface header has one implementation file per OS family.
if(WIN32)
  set(crash_handler_source crash_handler_windows.cpp)
  set(tablet_api_source tablet_api_windows.cpp)
else()
  set(crash_handler_source crash_handler_posix.cpp)
  set(tablet_api_source tablet_api_posix.cpp)
endif()

add_library(cre_platform STATIC
  crash_handler.h
  ${crash_handler_source})

target_include_directories(cre_platform PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cre_platform PUBLIC cxx_std_20)
cre_set_warnings(cre_platform)

# cre_platform_gui: OS-specific code that works through Qt's platform integration (on
# Windows, Qt's native interface for the tablet API). Its headers are Qt-free; only the
# application links it, so cre_platform itself stays headless (PRD D4).
add_library(cre_platform_gui STATIC
  tablet_api.h
  tablet_api_common.cpp
  ${tablet_api_source})

target_include_directories(cre_platform_gui PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cre_platform_gui PUBLIC cxx_std_20)
target_link_libraries(cre_platform_gui PRIVATE Qt6::Gui Qt6::GuiPrivate)
cre_set_warnings(cre_platform_gui)
