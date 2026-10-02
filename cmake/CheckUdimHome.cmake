# Script mode: fails if a source under SRC defines the UDIM numbering anywhere but its
# one home, core/image/udim.h (ADR-015 amended in the M4 paint slice: io, bake and paint
# each had their own kFirstUdim, tile struct and conversions).
#
#   cmake "-DSRC=<src dir>" -P CheckUdimHome.cmake
#
# A definition is a constant set to 1001 or 9999, or the arithmetic 1001 + u + 10 v
# written out (a literal 1001 or kFirstUdim plus something times 10).

if(NOT DEFINED SRC)
  message(FATAL_ERROR "CheckUdimHome: SRC is not set")
endif()

set(definition "(=[ \t]*(1001|9999)[ \t]*<semicolon>|1001[ \t]*[+]|kFirstUdim[ \t]*[+].*10[ \t]*[*]|[+][ \t]*10[ \t]*[*][ \t]*v[A-Za-z]*[ \t]*<semicolon>)")
file(GLOB_RECURSE sources "${SRC}/*.h" "${SRC}/*.cpp")
set(checked 0)
set(problems "")
foreach(source IN LISTS sources)
  if(source MATCHES "/core/image/udim[.](h|cpp)$")
    continue()
  endif()
  math(EXPR checked "${checked} + 1")
  # Read whole and split by hand: file(STRINGS) returns a CMake list, in which a
  # comment's unbalanced "[" (a half-open range) runs the lines after it together.
  # Brackets become parentheses and ";" a marker (which the pattern matches) before the
  # text becomes a list.
  file(READ "${source}" text)
  string(REPLACE "[" "(" text "${text}")
  string(REPLACE "]" ")" text "${text}")
  string(REPLACE ";" "<semicolon>" text "${text}")
  string(REPLACE "\n" ";" lines "${text}")
  foreach(line IN LISTS lines)
    if(line MATCHES "${definition}" AND NOT line MATCHES "^[ \t]*//")
      string(REPLACE "<semicolon>" "," shown "${line}")
      string(APPEND problems "\n  ${source}: ${shown}")
    endif()
  endforeach()
endforeach()

if(checked EQUAL 0)
  message(FATAL_ERROR "CheckUdimHome: no sources found under ${SRC}; cannot trust the check")
endif()
if(problems)
  message(FATAL_ERROR "UDIM numbering defined outside core/image/udim.h:${problems}")
endif()
message(STATUS "OK: ${checked} sources leave the UDIM numbering to core/image/udim.h.")
