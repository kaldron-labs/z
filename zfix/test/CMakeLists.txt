z_add_unit_tests(LIBRARIES ZfixFmt TESTS ZfixDeclTest ZfixCodecTest ZfixGroupTest
  ZfixUnionTest ZfixFrameTest)
z_add_unit_tests(LIBRARIES Zfix TESTS ZfixWorkTest ZfixSelectTest ZfixContextTest
  ZfixDispatchTest ZfixTraceTest ZfixIngressTest ZfixRawTest ZfixWireTest ZfixRxFramerTest
  ZfixLinkTest ZfixSessionTest ZfixSeqTest ZfixSeqTxTest ZfixLinkStateTest ZfixRxTest
  ZfixTxMsgTest ZfixTxTest ZfixLinkTxTest ZfixManagedTest ZfixRestoreTest ZfixSignTest)
z_add_unit_tests(LIBRARIES ZfixLoad TESTS ZfixLoadTest ZfixLoadRunTest)
z_add_unit_tests(LIBRARIES ZfixLoadFIX TESTS ZfixLoadFIXTest)
z_add_unit_test(ZfixDemoTest ZfixDemo.cc)
target_link_libraries(ZfixDemoTest PRIVATE Zfix)

function(z_add_fix_schema_tests test define failure first last)
  foreach(case RANGE ${first} ${last})
    set(definition "")
    if(define)
      set(definition "${define}=${case}")
    endif()
    set(should_compile OFF)
    if(case EQUAL 0)
      set(should_compile ON)
    endif()
    add_test(NAME "${test}-${case}" COMMAND "${CMAKE_COMMAND}"
      "-DCOMPILER=${CMAKE_CXX_COMPILER}" "-DCOMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET}"
      "-DSYSROOT=${CMAKE_SYSROOT}" "-DCOMPILE_FLAGS=${CMAKE_CXX_FLAGS}"
      "-DINCLUDE_DIRS=$<TARGET_PROPERTY:Zfix,INCLUDE_DIRECTORIES>" "-DDEBUG=${ZBuildDebug}"
      "-DTARGET_WINDOWS=${WIN32}"
      "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/${test}.cc"
      "-DDEFINITION=${definition}" "-DEXPECTED=${failure}" "-DSHOULD_COMPILE=${should_compile}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/compile-schema.cmake")
    z_set_test_dependency_path("${test}-${case}")
    set_tests_properties("${test}-${case}" PROPERTIES LABELS zfix-unit)
  endforeach()
endfunction()

z_add_fix_schema_tests(ZfixSchemaTest ZFIX_SCHEMA_CASE "static assertion failed" 0 38)
z_add_fix_schema_tests(ZfixSendSchemaTest "" "ZuTypeIn<Entry" 1 1)
z_add_fix_schema_tests(ZfixReplySchemaTest ZFIX_REPLY_CASE "ZuTypeIn<Response" 0 2)
