find_program(Z_XVFB_RUN xvfb-run REQUIRED)
z_add_test_executable(zgtkstartuptest zgtkstartuptest.cc)
target_link_libraries(zgtkstartuptest PRIVATE ZGtk)
set_target_properties(zgtkstartuptest PROPERTIES Z_TAP_RUNNER
  "${CMAKE_CURRENT_SOURCE_DIR}/zgtkstartuptest.sh")
z_register_tap_test(zgtkstartuptest)
set_tests_properties(zgtkstartuptest PROPERTIES
  ENVIRONMENT "ZGTK_STARTUP_BIN=$<TARGET_FILE:zgtkstartuptest>;ZGTK_XVFB_RUN=${Z_XVFB_RUN}")
