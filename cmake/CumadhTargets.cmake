# Helpers shared by every Cumadh target.

# Compiler warnings (as errors) and source encoding, for Cumadh's own targets only.
# Sources are UTF-8 (the project name has an é). Third-party headers are included
# with <...> and treated as external/system, so their warnings cannot fail our build.
function(cumadh_set_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE
      /W4 /WX /permissive- /utf-8 /Zc:__cplusplus /external:anglebrackets /external:W0)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Werror)
  endif()
endfunction()

# Deterministic floating point for the headless engines (cumadh_core, cumadh_sculpt), so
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
function(cumadh_set_deterministic_fp target)
  if(MSVC)
    target_compile_options(${target} PUBLIC /fp:precise)
  else()
    target_compile_options(${target} PUBLIC -ffp-contract=off)
  endif()
endfunction()

# Fails the configure step if `target` reaches Qt or Vulkan through its link graph.
#
# PRD D4 / ARCHITECTURE §1: core, io, platform and the engines must link neither Qt
# nor Vulkan. Call it after every target has been defined (end of the top-level
# CMakeLists.txt).
function(cumadh_assert_no_qt_or_vulkan target)
  cumadh_assert_link_graph_excludes(${target} "qt[0-9]*::|qt[0-9]+(core|gui|widgets)|vulkan|moltenvk"
    "Qt or Vulkan (PRD D4)")
endfunction()

# Fails the configure step if `target` reaches an image codec library: OpenImageIO
# and what it links are cumadh_io's alone (ADR-015); the core and the engines get images
# as core/image/image.h values.
function(cumadh_assert_no_image_codecs target)
  cumadh_assert_link_graph_excludes(${target} "openimageio|openexr|imath|tiff|png|jpeg|opencolorio"
    "an image codec (ADR-015: only cumadh_io links OpenImageIO)")
endfunction()

# Walks LINK_LIBRARIES and INTERFACE_LINK_LIBRARIES breadth-first from `target`, so an
# indirect dependency (core -> some lib -> Qt6::Core) is caught too, and fails if any
# library's name matches `pattern` (lower case).
function(cumadh_assert_link_graph_excludes target pattern what)
  set(pending ${target})
  set(visited "")
  while(pending)
    list(POP_FRONT pending current)
    if(current IN_LIST visited)
      continue()
    endif()
    list(APPEND visited "${current}")

    string(TOLOWER "${current}" lowered)
    if(lowered MATCHES "${pattern}")
      message(FATAL_ERROR
        "${target} must not depend on ${what}, but its link graph reaches '${current}'.")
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
