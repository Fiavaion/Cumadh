# Helpers shared by every Cré target.

# Compiler warnings (as errors) and source encoding, for Cré's own targets only.
# Sources are UTF-8 (the project name has an é). Third-party headers are included
# with <...> and treated as external/system, so their warnings cannot fail our build.
function(cre_set_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE
      /W4 /WX /permissive- /utf-8 /Zc:__cplusplus /external:anglebrackets /external:W0)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Werror)
  endif()
endfunction()

# Deterministic floating point for the headless engines (cre_core, cre_sculpt), so
# golden outputs (brush strokes, multires levels) are bit-identical on Windows, Linux
# and macOS. The one freedom compilers take under their default settings is
# contraction: fusing a * b + c into one fused multiply-add, which rounds once instead
# of twice. clang contracts within an expression by default (-ffp-contract=on), and on
# arm64 (Apple Silicon) every such expression has an FMA instruction to become; gcc may
# contract even across statements (-ffp-contract=fast, its default outside strict ISO
# modes) when the target has FMA. -ffp-contract=off forbids both. MSVC's default /fp:precise does not contract
# since Visual Studio 2022 (contractions need /fp:contract, and x64 code without
# /arch:AVX2 has no FMA instruction to contract into); it is stated here so /fp:fast can
# never slip in. PUBLIC: the inline maths in core headers (core/math/vec.h) is compiled
# in every consumer, and must round the same way there.
function(cre_set_deterministic_fp target)
  if(MSVC)
    target_compile_options(${target} PUBLIC /fp:precise)
  else()
    target_compile_options(${target} PUBLIC -ffp-contract=off)
  endif()
endfunction()

# Fails the configure step if `target` reaches Qt or Vulkan through its link graph.
#
# PRD D4 / ARCHITECTURE §1: core, io, platform and the engines must link neither Qt
# nor Vulkan. This walks LINK_LIBRARIES and INTERFACE_LINK_LIBRARIES breadth-first,
# so an indirect dependency (core -> some lib -> Qt6::Core) is caught too.
# Call it after every target has been defined (end of the top-level CMakeLists.txt).
function(cre_assert_no_qt_or_vulkan target)
  set(pending ${target})
  set(visited "")
  while(pending)
    list(POP_FRONT pending current)
    if(current IN_LIST visited)
      continue()
    endif()
    list(APPEND visited "${current}")

    string(TOLOWER "${current}" lowered)
    if(lowered MATCHES "qt[0-9]*::|qt[0-9]+(core|gui|widgets)|vulkan|moltenvk")
      message(FATAL_ERROR
        "${target} must not depend on Qt or Vulkan (PRD D4), but its link graph reaches '${current}'.")
    endif()

    if(NOT TARGET "${current}")
      continue()
    endif()

    get_target_property(type "${current}" TYPE)
    get_target_property(imported "${current}" IMPORTED)
    set(link_properties INTERFACE_LINK_LIBRARIES)
    if(NOT type STREQUAL "INTERFACE_LIBRARY" AND NOT imported)
      list(APPEND link_properties LINK_LIBRARIES)
    endif()

    foreach(property IN LISTS link_properties)
      get_target_property(libraries "${current}" ${property})
      if(NOT libraries)
        continue()
      endif()
      foreach(library IN LISTS libraries)
        # Static libraries record private deps as $<LINK_ONLY:dep>; unwrap to follow them.
        string(REGEX REPLACE "^\\$<LINK_ONLY:(.+)>$" "\\1" library "${library}")
        list(APPEND pending "${library}")
      endforeach()
    endforeach()
  endwhile()
endfunction()
