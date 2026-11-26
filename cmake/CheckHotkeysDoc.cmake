# Script mode: fails if docs/user/hotkeys.md differs from what the app writes from its default
# bindings (app/help/hotkey_sheet.h; PRD M6 "Full hotkey parity table with Mudbox", ADR-030).
#
#   cmake -DCUMADH=<cumadh executable> -DDOC=<docs/user/hotkeys.md> -DOUT=<scratch file>
#         -P CheckHotkeysDoc.cmake

cmake_minimum_required(VERSION 3.28)

foreach(variable CUMADH DOC OUT)
  if(NOT DEFINED ${variable})
    message(FATAL_ERROR "CheckHotkeysDoc: ${variable} is not set")
  endif()
endforeach()

file(REMOVE "${OUT}")
execute_process(COMMAND "${CUMADH}" --write-hotkeys-doc "${OUT}"
  RESULT_VARIABLE result
  ERROR_VARIABLE errors
  TIMEOUT 120)
if(NOT result EQUAL 0 OR NOT EXISTS "${OUT}")
  message(FATAL_ERROR "cumadh --write-hotkeys-doc failed (${result}): ${errors}")
endif()

file(READ "${OUT}" generated)
file(READ "${DOC}" committed)
# The repository stores text with LF (.gitattributes); a checkout may still have CRLF.
string(REPLACE "\r\n" "\n" committed "${committed}")
if(NOT generated STREQUAL committed)
  message(FATAL_ERROR "${DOC} is out of date with the app's default hotkeys. Regenerate it from the "
                      "build tree:\n  cumadh --write-hotkeys-doc docs/user/hotkeys.md\n(the app wrote ${OUT})")
endif()
message(STATUS "hotkeys.md matches the default bindings")
