include("${CMAKE_CURRENT_LIST_DIR}/ZcompReference.cmake")

z_add_test_executable(ZcompPeer zcomppeer.cc)
target_link_libraries(ZcompPeer PRIVATE ZcompReference)

z_add_test_executable(ZcompInteropTest zcompinteroptest.cc)
target_include_directories(ZcompInteropTest PRIVATE "${PROJECT_SOURCE_DIR}/zi/test")
target_link_libraries(ZcompInteropTest PRIVATE Zcomp)
add_dependencies(ZcompInteropTest ZcompPeer Zcomp_snappy Zcomp_lz4 Zcomp_zstd)
z_register_tap_test(ZcompInteropTest)
z_set_tap_properties(ZcompInteropTest PROPERTIES ENVIRONMENT
  "ZCOMP_PEER=$<TARGET_FILE:ZcompPeer>;ZCOMP_SNAPPY_MODULE=$<TARGET_FILE:Zcomp_snappy>;ZCOMP_LZ4_MODULE=$<TARGET_FILE:Zcomp_lz4>;ZCOMP_ZSTD_MODULE=$<TARGET_FILE:Zcomp_zstd>")
