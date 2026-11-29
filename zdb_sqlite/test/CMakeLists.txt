z_add_tap_test(ZdbSLTest ../src/ZdbSLCodec.cc)
target_include_directories(ZdbSLTest PRIVATE ../src)
target_link_libraries(ZdbSLTest PRIVATE ZdbSL)
