z_require_zi_test_support()

z_add_unit_tests(LIBRARIES ZiTest TESTS
  ZiFileTest ZiFileAgeTest ZiGlobTest ZiRingTest ZiRingTest2 ZiIOBufTest ZiEventLoopTest
  ZiDirTest ZiIPTest ZiModuleTest ZiPlatformTest ZiIOContextTest ZiCSVTest ZiRxTest ZiTxTest
  ZiTxStreamTest ZiRxStreamTest ZiLogTest ZiMxLoopTest ZiDaemonTest ZiPIDFileTest
  ZiResolverTest)

if(WIN32)
  z_add_unit_tests(LIBRARIES ZiTest TESTS ZiMxStopTest)
  set_tests_properties(ZiMxStopTest PROPERTIES TIMEOUT 30)
endif()
