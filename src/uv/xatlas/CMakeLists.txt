# cre_xatlas: xatlas (MIT), vendored with Cré's light fork (third_party/xatlas/FORK.md):
# vcpkg has no port at our baseline. Third-party code: neither our warning flags nor
# clang-format.
#
# Optimised in every configuration, as a vcpkg library would be: unoptimised, one unwrap
# of the test head takes about 16 s instead of well under one, and the debug tests would
# spend minutes inside xatlas. Its own debug asserts stay on in debug builds. A directory
# of its own, so dropping MSVC's run-time checks (which /O2 refuses) touches nothing else.
set(CRE_XATLAS_DIR "${PROJECT_SOURCE_DIR}/third_party/xatlas")
if(MSVC)
  foreach(flag IN ITEMS /RTC1 /Od /Ob0)
    string(REPLACE "${flag}" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  endforeach()
endif()
add_library(cre_xatlas STATIC "${CRE_XATLAS_DIR}/xatlas.cpp" "${CRE_XATLAS_DIR}/xatlas.h")
target_include_directories(cre_xatlas SYSTEM PUBLIC "${CRE_XATLAS_DIR}")
target_link_libraries(cre_xatlas PRIVATE Threads::Threads)
target_compile_features(cre_xatlas PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(cre_xatlas PRIVATE $<$<CONFIG:Debug>:/O2 /Ob2>)
else()
  target_compile_options(cre_xatlas PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
cre_set_deterministic_fp(cre_xatlas)
