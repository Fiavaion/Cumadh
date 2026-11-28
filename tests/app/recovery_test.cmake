# Script mode: crash recovery across two processes (PRD M6 "Autosave + crash recovery";
# ADR-028; TD-003).
#
#   cmake -DCUMADH=<cumadh executable> -DPROFILE=<scratch folder> -DMODE=crash|torn|smoke|dump
#         [-DKIND=<--crash-kind value>] -P recovery_test.cmake
#
# crash: `cumadh --crash-test` autosaves a generated scene and crashes on purpose; this checks
#        the abnormal exit, the crash file (a minidump on Windows, a text report elsewhere),
#        the stderr line, the session marker and the autosave left behind, then runs
#        `cumadh --recover-test`, which must recover the copy bit for bit (exit 0) and end
#        cleanly, leaving no marker and no autosave.
# torn:  as crash, with a newer autosave beside the good one that does not open (a copy a
#        crash left torn, review F1): the recovery must fall back to the good one.
# dump:  the first half of crash only, for the other ways to end (KIND: abort, invalid-parameter,
#        worker-overflow; TD-031, TD-045): each must leave the same crash file and stderr line.
# smoke: the same with the application running: `cumadh --smoke-autosave` sculpts, autosaves and
#        crashes; `cumadh --smoke-autosave-recover` recovers from the prompt (smoke_autosave.h).

foreach(required CUMADH PROFILE MODE)
  if(NOT DEFINED ${required})
    message(FATAL_ERROR "recovery_test: ${required} is not set")
  endif()
endforeach()
if(MODE STREQUAL "crash" OR MODE STREQUAL "torn" OR MODE STREQUAL "dump")
  set(first --crash-test)
  if(DEFINED KIND)
    list(APPEND first --crash-kind "${KIND}")
  endif()
  set(second --recover-test)
elseif(MODE STREQUAL "smoke")
  set(first --smoke-autosave)
  set(second --smoke-autosave-recover)
else()
  message(FATAL_ERROR "recovery_test: MODE must be crash, torn, smoke or dump")
endif()

file(REMOVE_RECURSE "${PROFILE}")
file(MAKE_DIRECTORY "${PROFILE}")

execute_process(COMMAND "${CUMADH}" ${first} --profile "${PROFILE}"
  RESULT_VARIABLE crashed OUTPUT_VARIABLE first_out ERROR_VARIABLE first_err ENCODING UTF-8)
message("${CUMADH} ${first}: ${crashed}\n${first_out}${first_err}")
if(crashed STREQUAL "0")
  message(FATAL_ERROR "${first} exited normally; it should have crashed")
endif()
if(NOT first_err MATCHES "crashed: ")
  message(FATAL_ERROR "the crash handler did not write its stderr line")
endif()
if(WIN32)
  file(GLOB crash_files "${PROFILE}/crashes/cumadh-*.dmp")
else()
  file(GLOB crash_files "${PROFILE}/crashes/cumadh-*.txt")
endif()
list(LENGTH crash_files crash_count)
if(NOT crash_count EQUAL 1)
  message(FATAL_ERROR "expected one crash file in ${PROFILE}/crashes, found ${crash_count}")
endif()
file(SIZE "${crash_files}" crash_size)
if(crash_size LESS 16)
  message(FATAL_ERROR "the crash file ${crash_files} is empty (${crash_size} bytes)")
endif()
if(WIN32)
  file(READ "${crash_files}" signature LIMIT 4 HEX)
  if(NOT signature STREQUAL "4d444d50") # "MDMP"
    message(FATAL_ERROR "${crash_files} is not a minidump (it starts with 0x${signature})")
  endif()
endif()
file(GLOB markers "${PROFILE}/sessions/*.lock")
list(LENGTH markers marker_count)
if(NOT marker_count EQUAL 1)
  message(FATAL_ERROR "expected the crashed session's marker, found ${marker_count}")
endif()
file(GLOB_RECURSE autosaves "${PROFILE}/autosave/*.cumadh")
if(NOT autosaves)
  message(FATAL_ERROR "the crashed session left no autosave")
endif()
message("crash file ${crash_files} (${crash_size} bytes), marker ${markers}, autosaves ${autosaves}")
if(MODE STREQUAL "dump")
  message("PASS: ${first} left a crash file, the session marker and the autosave")
  return()
endif()
if(MODE STREQUAL "torn")
  list(GET autosaves 0 good_copy)
  get_filename_component(scene_folder "${good_copy}" DIRECTORY)
  file(WRITE "${scene_folder}/autosave-999999.cumadh" "PK, torn by a crash")
endif()

execute_process(COMMAND "${CUMADH}" ${second} --profile "${PROFILE}"
  RESULT_VARIABLE recovered OUTPUT_VARIABLE second_out ERROR_VARIABLE second_err ENCODING UTF-8)
message("${CUMADH} ${second}: ${recovered}\n${second_out}${second_err}")
if(NOT recovered STREQUAL "0")
  message(FATAL_ERROR "${second} failed (${recovered})")
endif()
# The path is compared as text, not as a pattern: a profile path may hold regex characters,
# and cumadh writes UTF-8 (hence ENCODING above; TD-059).
set(recovered_good FALSE)
if(MODE STREQUAL "torn")
  string(REPLACE "
" ";" second_lines "${second_out}")
  foreach(line IN LISTS second_lines)
    string(FIND "${line}" "recovered " at_word)
    string(FIND "${line}" "${good_copy}" at_path)
    if(at_word GREATER -1 AND at_path GREATER at_word)
      set(recovered_good TRUE)
    endif()
  endforeach()
endif()
if(MODE STREQUAL "torn" AND NOT recovered_good)
  message(FATAL_ERROR "the torn copy did not give way to ${good_copy}")
endif()
file(GLOB markers_left "${PROFILE}/sessions/*.lock")
if(markers_left)
  message(FATAL_ERROR "session markers left after the clean exit: ${markers_left}")
endif()
file(GLOB_RECURSE autosaves_left "${PROFILE}/autosave/*")
if(autosaves_left)
  message(FATAL_ERROR "autosaves left after recovery and a clean exit: ${autosaves_left}")
endif()
message("PASS: recovered, and the clean exit removed the marker and the autosaves")
