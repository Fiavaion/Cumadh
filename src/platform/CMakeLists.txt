# cre_platform: the only place OS-specific code may live (CLAUDE.md).
# Each interface header has one implementation file per OS family.
if(WIN32)
  set(crash_handler_source crash_handler_windows.cpp)
else()
  set(crash_handler_source crash_handler_posix.cpp)
endif()

add_library(cre_platform STATIC
  crash_handler.h
  ${crash_handler_source})

target_include_directories(cre_platform PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cre_platform PUBLIC cxx_std_20)
cre_set_warnings(cre_platform)
