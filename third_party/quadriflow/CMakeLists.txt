# cumadh_quadriflow: QuadriFlow (BSD-3-Clause, README.cumadh.md), the quad remesher PRD D6
# names, vendored with Cumadh's changes (patches/cumadh.patch) and built as a static library
# for src/remesh alone. Its solver needs Eigen (vcpkg, MPL-2.0, EIGEN_MPL2_ONLY) and
# LEMON's flow algorithms (Boost Software Licence 1.0, header-only here). Not Cumadh's
# code: no warnings of ours, no clang-format, and no Qt or Vulkan (the top-level checks
# cover it through cumadh_remesh).
#
# Optimised in every configuration, Debug included: the remesher is numeric code that runs
# hundreds of times slower unoptimised (Eigen's expression templates, deep call chains),
# and the Debug test suite remeshes real meshes. MSVC refuses /O2 with the run-time checks
# Debug adds (/RTC1), so this directory drops them for its own target.

find_package(Eigen3 CONFIG REQUIRED)

set(CUMADH_QUADRIFLOW_DIR "${CMAKE_CURRENT_LIST_DIR}")

add_library(cumadh_quadriflow STATIC
  src/adjacent-matrix.cpp
  src/adjacent-matrix.hpp
  src/compare-key.hpp
  src/config.hpp
  src/dedge.cpp
  src/dedge.hpp
  src/disajoint-tree.hpp
  src/dset.hpp
  src/field-math.hpp
  src/flow.hpp
  src/hierarchy.cpp
  src/hierarchy.hpp
  src/merge-vertex.cpp
  src/merge-vertex.hpp
  src/optimizer.cpp
  src/optimizer.hpp
  src/parametrizer.cpp
  src/parametrizer-flip.cpp
  src/parametrizer-int.cpp
  src/parametrizer-mesh.cpp
  src/parametrizer-scale.cpp
  src/parametrizer-sing.cpp
  src/parametrizer.hpp
  src/post-solver.hpp
  src/serialize.hpp
  src/subdivide.cpp
  src/subdivide.hpp)

# SYSTEM: Cumadh's sources include these headers without taking their warnings.
target_include_directories(cumadh_quadriflow SYSTEM PUBLIC
  "${CUMADH_QUADRIFLOW_DIR}/src"
  "${CUMADH_QUADRIFLOW_DIR}/3rd"
  "${CUMADH_QUADRIFLOW_DIR}/3rd/pcg32"
  "${CUMADH_QUADRIFLOW_DIR}/3rd/lemon-1.3.1")
target_link_libraries(cumadh_quadriflow PUBLIC Eigen3::Eigen)
target_compile_features(cumadh_quadriflow PUBLIC cxx_std_20)
# EIGEN_MPL2_ONLY: refuse any Eigen part under another licence (QuadriFlow then solves
# with SparseLU). EIGEN_DONT_PARALLELIZE: Eigen's own OpenMP use made each SparseLU solve
# of the final position pass take 10 s instead of 0.05 s (its dense kernels start threads
# for tiny blocks); QuadriFlow's own loops stay parallel. PUBLIC, so every file including
# Eigen through these headers agrees. LEMON_ONLY_TEMPLATES: LEMON's INVALID and friends as
# inline constants, so none of its .cc files is needed.
target_compile_definitions(cumadh_quadriflow PUBLIC EIGEN_MPL2_ONLY EIGEN_DONT_PARALLELIZE LEMON_ONLY_TEMPLATES)

# OpenMP where the compiler has it (MSVC's vcomp, GCC's libgomp: compiler runtimes, not
# new libraries): QuadriFlow's field solvers run their graph-colouring phases in parallel
# (WITH_OMP), and the result does not depend on the thread count (each phase updates
# vertices that do not neighbour each other). Apple's clang has none without libomp, a
# dependency Cumadh does not take: QuadriFlow then runs on one thread (docs/STATUS.md M5).
find_package(OpenMP COMPONENTS CXX)
if(OpenMP_CXX_FOUND)
  target_link_libraries(cumadh_quadriflow PRIVATE OpenMP::OpenMP_CXX)
  target_compile_definitions(cumadh_quadriflow PRIVATE WITH_OMP)
endif()

if(MSVC)
  string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  string(REPLACE "/Od" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  string(REPLACE "/Ob0" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  # M_PI in QuadriFlow's headers, which src/remesh/quad_remesh.cpp includes too
  # (LESSON-BUILD-010). PUBLIC stops at cumadh_remesh, which links this library privately.
  target_compile_definitions(cumadh_quadriflow PUBLIC _USE_MATH_DEFINES PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_compile_options(cumadh_quadriflow PRIVATE /W0 /utf-8 /bigobj /permissive- $<$<CONFIG:Debug>:/O2 /Ob2>)
else()
  # -ffp-contract=off: the same rounding as Cumadh's engines (cmake/CumadhTargets.cmake).
  target_compile_options(cumadh_quadriflow PRIVATE -w -ffp-contract=off $<$<CONFIG:Debug>:-O2>)
endif()
