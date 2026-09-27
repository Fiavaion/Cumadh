# Script mode: fails if BINARY imports a Qt or Vulkan shared library.
#
#   cmake -DBINARY=<exe> -DTOOL=<dumpbin|otool|objdump> -DTOOL_ARG=<arg>
#         -DEXPECTED=<regex of an import that must be present> -P CheckNoQtOrVulkanImports.cmake
#
# Tools: dumpbin /dependents (Windows), otool -L (macOS), objdump -p (Linux).

foreach(required BINARY TOOL TOOL_ARG EXPECTED)
  if(NOT DEFINED ${required})
    message(FATAL_ERROR "CheckNoQtOrVulkanImports: ${required} is not set")
  endif()
endforeach()

execute_process(
  COMMAND "${TOOL}" "${TOOL_ARG}" "${BINARY}"
  OUTPUT_VARIABLE listing
  ERROR_VARIABLE tool_errors
  RESULT_VARIABLE tool_result)

if(NOT tool_result EQUAL 0)
  message(FATAL_ERROR "'${TOOL} ${TOOL_ARG}' failed (${tool_result}): ${tool_errors}")
endif()

string(TOLOWER "${listing}" lowered)
# The tools echo the binary's own path; drop it so a checkout path cannot cause a match.
cmake_path(GET BINARY FILENAME binary_name)
string(TOLOWER "${BINARY};${binary_name}" own_names)
foreach(name IN LISTS own_names)
  string(REPLACE "${name}" "" lowered "${lowered}")
endforeach()

if(NOT lowered MATCHES "${EXPECTED}")
  message(FATAL_ERROR "Import listing does not mention '${EXPECTED}'; cannot trust it:\n${listing}")
endif()

if(lowered MATCHES "(qt[0-9][a-z]*|vulkan|moltenvk)[^\n]*")
  message(FATAL_ERROR "${BINARY} imports '${CMAKE_MATCH_0}'; headless code must not link Qt or Vulkan.")
endif()

message(STATUS "OK: ${BINARY} imports no Qt or Vulkan library.")
