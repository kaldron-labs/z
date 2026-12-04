include(../test/toml-support.cmake)
z_require_zv_toml_test()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_custom_target(zvtomlinterop)
add_dependencies(zvtomlinterop ZvTOMLTest)
set_target_properties(zvtomlinterop PROPERTIES Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/zvtomlinterop.py")
z_register_tap_test(zvtomlinterop)
set_property(TARGET "zvtomlinterop" PROPERTY Z_TAP_INTERPRETER "${Python3_EXECUTABLE}")
set_property(TEST zvtomlinterop APPEND PROPERTY ENVIRONMENT
  "ZV_TOML_PRODUCER=$<TARGET_FILE:ZvTOMLTest>"
  "PYTHONDONTWRITEBYTECODE=1")
