z_require_zi_test_support()
add_library(ZdfFailingCodec MODULE zdffailingcodec.cc)
z_target_build_options(ZdfFailingCodec)
target_link_libraries(ZdfFailingCodec PRIVATE Z::comp)
set_target_properties(ZdfFailingCodec PROPERTIES
  OUTPUT_NAME Zcomp_lz4
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/failing-codec")
if(WIN32)
  set_target_properties(ZdfFailingCodec PROPERTIES PREFIX "" WINDOWS_EXPORT_ALL_SYMBOLS OFF)
endif()
z_add_test_executable(ZdfPersistenceTest zdfpersistencetest.cc)
z_register_tap_test(ZdfPersistenceTest)
target_link_libraries(ZdfPersistenceTest PRIVATE ZdfDB ZiTest)
add_dependencies(ZdfPersistenceTest ZdbSL Zcomp_snappy Zcomp_lz4 Zcomp_zstd ZdfFailingCodec)
z_set_tap_properties(ZdfPersistenceTest PROPERTIES RUN_SERIAL TRUE TIMEOUT 180
  ENVIRONMENT "ZDB_MODULE=$<TARGET_FILE:ZdbSL>;ZDF_LIBDIR=$<TARGET_FILE_DIR:Zcomp_lz4>;ZDF_FAILING_CODEC_DIR=$<TARGET_FILE_DIR:ZdfFailingCodec>")
