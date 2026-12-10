z_add_unit_tests(LIBRARIES Zm TESTS
  ZmAllocatorTest ZmCacheTest ZmCodecTest ZmConditionTest ZmEngineTest
  ZmRingTest2 ZmRingTest3 ZmFnTest ZmRBTest ZmRandomTest ZmBitmapTest
  ZmSchedTest ZmTest ZmHashTest2 ZmLHTest ZmHashCleanup ZmTIDTest
  ZmAllocTest ZmScratchTest ZmDemangleTest ZmPQueueTest ZmPQRxTest
  ZmPQTxTest ZmQueueTest ZmRWLockTest ZmRingFnTest ZmStackTest ZmTimeTest
  ZmAssertTest ZmPolyHashTest ZmPolyCacheTest ZmWatchTest ZmThreadExitTest
  ZmHeapAllocTest ZmRingWaitTest ZmSchedServiceTest ZmTimeoutTest)

# Recompile Zm with the test hooks in each executable. The production DSO is untouched.
get_target_property(zm_sources Zm SOURCES)
get_target_property(zm_source_dir Zm SOURCE_DIR)
get_target_property(zm_link_libraries Zm LINK_LIBRARIES)
list(REMOVE_ITEM zm_sources ZmHeap.cc)
list(TRANSFORM zm_sources PREPEND "${zm_source_dir}/")
z_add_unit_test(ZmHeapTest ${zm_sources})
target_compile_definitions(ZmHeapTest PRIVATE Zm_EXPORTS ZmHeap_TEST)
target_include_directories(ZmHeapTest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ZmHeapTest PRIVATE ${zm_link_libraries})
z_add_unit_test(ZmSchedProgressTest "${zm_source_dir}/ZmHeap.cc" ${zm_sources})
target_compile_definitions(ZmSchedProgressTest PRIVATE Zm_EXPORTS ZmSchedProgress_TEST)
target_include_directories(ZmSchedProgressTest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ZmSchedProgressTest PRIVATE ${zm_link_libraries})

if(NOT WIN32)
  z_add_unit_tests(LIBRARIES Zm TESTS ZmSpecificTest)
endif()

add_library(ZmBTTestLib2 SHARED EXCLUDE_FROM_ALL ZmBTTestLib2.cc)
z_target_build_options(ZmBTTestLib2)
target_link_libraries(ZmBTTestLib2 PRIVATE Zm)
add_library(ZmBTTestLib SHARED EXCLUDE_FROM_ALL ZmBTTestLib.cc)
z_target_build_options(ZmBTTestLib)
target_link_libraries(ZmBTTestLib PRIVATE Zm ZmBTTestLib2)
z_add_unit_tests(LIBRARIES Zm ZmBTTestLib TESTS ZmBTTest)
