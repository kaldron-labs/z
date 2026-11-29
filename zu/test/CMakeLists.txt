z_add_unit_tests(LIBRARIES Zu TESTS
  ZuInspectTest ZuHashTest ZuCmpTest ZuBoxTest
  ZuArrayTest ZuTupleTest ZuIDTest ZuUTFTest ZuBitmapTest
  ZuArrayFnTest ZuBitfieldTest ZuBitmapCTest ZuSpanTest
  ZuDecimalTest ZuSearchTest ZuStructTest ZuTLTest
  ZuAxorTest ZuPtrTest ZuTimeTest ZuEndianTest
  ZuStreamTest ZuBitStreamTest ZuMatchTest
  ZuBase64Test ZuBase64URLTest ZuBase32Test ZuHexTest ZuPercentTest
  ZuInvokeSwitchTest ZuMArrayIterTest ZuLibTest ZuNumConvTest ZuNXTest ZuFPTest
  ZuIntrinTest ZuPreprocTest ZuTimeCTest ZuTokenizerTest ZuTest
  ZuDemangleTest ZuSemVerTest)
target_compile_options(ZuMatchTest PRIVATE -O3 -g1)
