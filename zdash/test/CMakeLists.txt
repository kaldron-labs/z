include(module.cmake)
find_program(Z_DASH_SH NAMES sh REQUIRED)

z_add_staged_tap_script(ZdashTest "${CMAKE_CURRENT_SOURCE_DIR}/ZdashTest.sh" "${Z_DASH_SH}")
add_dependencies(ZdashTest zdash zdash_test)
set_target_properties(ZdashTest PROPERTIES Z_TAP_DIRECTORY zdash/test)
set_property(TARGET ZdashTest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/ZdashTest.sh" zdash/test/ZdashTest.sh
  "${CMAKE_CURRENT_SOURCE_DIR}/fontconfig.lsan" zdash/test/fontconfig.lsan
  "${PROJECT_SOURCE_DIR}/zi/itest/zi-test-residue.sh" zi/itest/zi-test-residue.sh)
set_property(TEST ZdashTest APPEND PROPERTY ENVIRONMENT
  "ZDASH_BIN=$<TARGET_FILE:zdash>" "ZDASH_TEST=$<TARGET_FILE:zdash_test>"
  "ZDASH_SRCDIR=${PROJECT_SOURCE_DIR}/zdash/src")
