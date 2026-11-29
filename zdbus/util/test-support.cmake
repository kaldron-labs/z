include_guard(GLOBAL)

function(z_require_dbus_test_bus)
  if(NOT TARGET zdbusbus)
    z_add_test_executable(zdbusbus "${PROJECT_SOURCE_DIR}/zdbus/util/zdbusbus.cc")
    target_link_libraries(zdbusbus PRIVATE Zdbus)
  endif()
endfunction()
