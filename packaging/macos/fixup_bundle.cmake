# Makes the Cumadh.app that `cmake --install` assembled self-contained and runnable (ADR-029):
#
# 1. every library reference that is not the system's points into Contents/Frameworks through
#    @rpath, and every library it names is there (a missing one stops the install);
# 2. no Mach-O keeps an absolute LC_RPATH from the build machine (vcpkg's folders), and Qt's
#    plugins find Contents/Frameworks through their own LC_RPATH;
# 3. every Mach-O, then the bundle, is signed ad hoc: Apple Silicon runs no unsigned code, and
#    install_name_tool invalidates the signature the linker made. tools/package_macos.sh signs
#    everything again with a Developer ID for distribution.
#
# Run by the install step (cmake/CumadhInstallMacOS.cmake) with CUMADH_BUNDLE set to the installed
# Cumadh.app, or by hand: cmake -DCUMADH_BUNDLE=<prefix>/Cumadh.app -P packaging/macos/fixup_bundle.cmake

if(NOT IS_DIRECTORY "${CUMADH_BUNDLE}/Contents/MacOS")
  message(FATAL_ERROR "fixup_bundle: no app bundle at '${CUMADH_BUNDLE}'")
endif()
find_program(CUMADH_OTOOL otool REQUIRED)
find_program(CUMADH_INSTALL_NAME_TOOL install_name_tool REQUIRED)
find_program(CUMADH_CODESIGN codesign REQUIRED)

set(frameworks_dir "${CUMADH_BUNDLE}/Contents/Frameworks")
set(executable "${CUMADH_BUNDLE}/Contents/MacOS/cumadh")

# The Mach-O files to fix: the executable, the libraries (not the symlinks naming them) and the
# plugins.
file(GLOB library_paths LIST_DIRECTORIES false "${frameworks_dir}/*.dylib")
set(libraries)
foreach(path IN LISTS library_paths)
  if(NOT IS_SYMLINK "${path}")
    list(APPEND libraries "${path}")
  endif()
endforeach()
file(GLOB_RECURSE plugins LIST_DIRECTORIES false "${CUMADH_BUNDLE}/Contents/PlugIns/*.dylib")

# Reads `file`'s load commands (`otool -l`): its install name (LC_ID_DYLIB, libraries only),
# the libraries it loads and its LC_RPATH entries. A universal file lists each architecture's
# commands; duplicates are removed.
function(cumadh_read_load_commands file out_id out_dependencies out_rpaths)
  execute_process(COMMAND "${CUMADH_OTOOL}" -l "${file}"
    OUTPUT_VARIABLE text ERROR_VARIABLE error RESULT_VARIABLE result)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "fixup_bundle: otool -l ${file} failed: ${error}")
  endif()
  string(REPLACE "\n" ";" lines "${text}")
  set(command "")
  set(id "")
  set(dependencies)
  set(rpaths)
  foreach(line IN LISTS lines)
    string(STRIP "${line}" line)
    if(line MATCHES "^cmd (LC_[A-Z_]+)$")
      set(command "${CMAKE_MATCH_1}")
    elseif(line MATCHES "^name (.+) \\(offset [0-9]+\\)$")
      set(name "${CMAKE_MATCH_1}")
      if(command STREQUAL "LC_ID_DYLIB")
        set(id "${name}")
      elseif(command MATCHES "^LC_(LOAD|LOAD_WEAK|REEXPORT|LAZY_LOAD|LOAD_UPWARD)_DYLIB$")
        list(APPEND dependencies "${name}")
      endif()
    elseif(line MATCHES "^path (.+) \\(offset [0-9]+\\)$" AND command STREQUAL "LC_RPATH")
      list(APPEND rpaths "${CMAKE_MATCH_1}")
    endif()
  endforeach()
  list(REMOVE_DUPLICATES dependencies)
  list(REMOVE_DUPLICATES rpaths)
  set(${out_id} "${id}" PARENT_SCOPE)
  set(${out_dependencies} "${dependencies}" PARENT_SCOPE)
  set(${out_rpaths} "${rpaths}" PARENT_SCOPE)
endfunction()

# Fixes one Mach-O. `required_rpath` is the LC_RPATH it must have to reach Contents/Frameworks
# ("" for the libraries there, which resolve @rpath through the executable's).
function(cumadh_fix_macho file required_rpath)
  cumadh_read_load_commands("${file}" id dependencies rpaths)
  get_filename_component(file_name "${file}" NAME)
  set(changes)
  if(id AND NOT id MATCHES "^@")
    get_filename_component(id_name "${id}" NAME)
    list(APPEND changes -id "@rpath/${id_name}")
  endif()
  foreach(dependency IN LISTS dependencies)
    if(dependency MATCHES "^/usr/lib/" OR dependency MATCHES "^/System/Library/")
      continue() # the system's own
    elseif(dependency MATCHES "^@rpath/(.+)$")
      set(name "${CMAKE_MATCH_1}")
    else() # an absolute path on the build machine, or relative to @loader_path or @executable_path
      get_filename_component(name "${dependency}" NAME)
      list(APPEND changes -change "${dependency}" "@rpath/${name}")
    endif()
    if(NOT EXISTS "${frameworks_dir}/${name}")
      message(FATAL_ERROR "fixup_bundle: ${file_name} loads ${dependency}, which is not in Contents/Frameworks")
    endif()
  endforeach()
  foreach(rpath IN LISTS rpaths)
    if(NOT rpath MATCHES "^@")
      list(APPEND changes -delete_rpath "${rpath}")
    endif()
  endforeach()
  # (list(FIND), not if(IN_LIST): install scripts run without the project's policy settings.)
  list(FIND rpaths "${required_rpath}" required_index)
  if(required_rpath AND required_index EQUAL -1)
    list(APPEND changes -add_rpath "${required_rpath}")
  endif()
  if(changes)
    execute_process(COMMAND "${CUMADH_INSTALL_NAME_TOOL}" ${changes} "${file}"
      ERROR_VARIABLE error RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "fixup_bundle: install_name_tool ${changes} ${file} failed: ${error}")
    endif()
  endif()
endfunction()

function(cumadh_sign_ad_hoc path)
  execute_process(COMMAND "${CUMADH_CODESIGN}" --force --sign - "${path}"
    ERROR_VARIABLE error RESULT_VARIABLE result)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "fixup_bundle: codesign --sign - ${path} failed: ${error}")
  endif()
endfunction()

foreach(library IN LISTS libraries)
  cumadh_fix_macho("${library}" "")
endforeach()
foreach(plugin IN LISTS plugins)
  # PlugIns/<kind>/libx.dylib -> Contents/Frameworks.
  cumadh_fix_macho("${plugin}" "@loader_path/../../Frameworks")
endforeach()
cumadh_fix_macho("${executable}" "@executable_path/../Frameworks")

# Nested code first, the bundle (which signs the executable and seals the resources) last.
foreach(path IN LISTS libraries plugins)
  cumadh_sign_ad_hoc("${path}")
endforeach()
cumadh_sign_ad_hoc("${CUMADH_BUNDLE}")
list(LENGTH libraries library_count)
list(LENGTH plugins plugin_count)
message(STATUS "fixup_bundle: ${library_count} libraries and ${plugin_count} plugins in ${CUMADH_BUNDLE}, signed ad hoc")
