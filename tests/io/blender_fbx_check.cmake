# Script mode: Cumadh's FBX export imported in Blender (ADR-021).
#
#   cmake -DSAMPLE=<cumadh_fbx_export_sample> -DSCRIPT=<blender_fbx_check.py> -DOUT=<folder>
#         [-DBLENDER=<blender executable>] -P blender_fbx_check.cmake
#
# Writes the sample, then runs Blender on it. Without Blender it prints "Blender not found"
# and the test is reported as skipped (SKIP_REGULAR_EXPRESSION).

foreach(required SAMPLE SCRIPT OUT)
  if(NOT DEFINED ${required})
    message(FATAL_ERROR "blender_fbx_check: ${required} is not set")
  endif()
endforeach()

if(NOT BLENDER OR NOT EXISTS "${BLENDER}")
  message("Blender not found (set CUMADH_BLENDER to its executable): the FBX import check is skipped.")
  return()
endif()

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
execute_process(COMMAND "${SAMPLE}" "${OUT}" RESULT_VARIABLE sample_result)
if(NOT sample_result EQUAL 0)
  message(FATAL_ERROR "cumadh_fbx_export_sample failed (${sample_result})")
endif()

execute_process(
  COMMAND "${BLENDER}" --background --factory-startup --python "${SCRIPT}" -- "${OUT}/expected.json"
  RESULT_VARIABLE blender_result
  OUTPUT_VARIABLE blender_output
  ERROR_VARIABLE blender_output)
message("${blender_output}")
if(NOT blender_result EQUAL 0 OR NOT blender_output MATCHES "PASS")
  message(FATAL_ERROR "Blender's import of the FBX export did not match (exit ${blender_result})")
endif()
