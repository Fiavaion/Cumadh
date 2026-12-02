# cumadh_uv_solver: the chart flattening of Auto UV's few-seams method (uv/flatten.h,
# ADR-034), on Eigen's sparse LU (vcpkg eigen3, MPL-2.0, already Cumadh's for QuadriFlow;
# EIGEN_MPL2_ONLY refuses any part under another licence).
#
# Optimised in every configuration, as cumadh_xatlas is: Eigen's expression templates run
# tens of times slower unoptimised, and an unwrap flattens a chart dozens of times. A
# directory of its own, so dropping MSVC's run-time checks (which /O2 refuses) touches
# nothing else.
if(MSVC)
  foreach(flag IN ITEMS /RTC1 /Od /Ob0)
    string(REPLACE "${flag}" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  endforeach()
endif()
find_package(Eigen3 CONFIG REQUIRED)
add_library(cumadh_uv_solver STATIC ../flatten.h ../flatten.cpp)
target_link_libraries(cumadh_uv_solver PUBLIC cumadh_core PRIVATE Eigen3::Eigen)
target_compile_definitions(cumadh_uv_solver PRIVATE EIGEN_MPL2_ONLY EIGEN_DONT_PARALLELIZE)
target_compile_features(cumadh_uv_solver PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(cumadh_uv_solver PRIVATE $<$<CONFIG:Debug>:/O2 /Ob2>)
else()
  target_compile_options(cumadh_uv_solver PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
cumadh_set_warnings(cumadh_uv_solver)
cumadh_set_deterministic_fp(cumadh_uv_solver)
