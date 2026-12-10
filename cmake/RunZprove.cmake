cmake_minimum_required(VERSION 3.25)

include("${manifest}")
cmake_path(SET logdir "$ENV{Z_LOGDIR}")
if(logdir STREQUAL "")
  set(logdir "${source_root}/logs")
endif()
cmake_path(ABSOLUTE_PATH logdir BASE_DIRECTORY "${source_root}" NORMALIZE)
set(ENV{Z_LOGDIR} "${logdir}")

if(WIN32)
  set(path_separator ";")
else()
  set(path_separator ":")
endif()
foreach(directory IN LISTS test_path)
  cmake_path(NATIVE_PATH directory directory)
  set(ENV{PATH} "${directory}${path_separator}$ENV{PATH}")
endforeach()
if(asan)
  set(ENV{LSAN_OPTIONS} "$ENV{LSAN_OPTIONS}:suppressions=${asan}")
endif()

execute_process(COMMAND "${node}" "${runner}" --norc --nocolor --failures --comments --parse
  -l "${logdir}" ${rules} --rules "par=**" -- ${emitters}
  WORKING_DIRECTORY "${binary_dir}" COMMAND_ECHO STDOUT
  OUTPUT_VARIABLE output ECHO_OUTPUT_VARIABLE RESULT_VARIABLE status)
if(NOT status STREQUAL "0")
  message(FATAL_ERROR "zprove exited with status ${status}")
endif()
if(output MATCHES "(^|\n)Result: NOTESTS\r?\n?$")
  message("Z suite skipped: all programs skipped")
endif()
