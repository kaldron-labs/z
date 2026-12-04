# Literal initializers and repeated reads

The five `repeated_pure_read` findings in Zu came from independent integer
initializers. Four pointed to adjacent zero initializers in
[ZuBitStream.hh](../../../zu/src/ZuBitStream.hh), [ZuSemVer.hh](../../../zu/src/ZuSemVer.hh),
and [ZuUTF.hh](../../../zu/src/ZuUTF.hh). The fifth pointed to two independent
macro checks that both expanded to `1` in [ZuPreprocTest.cc](../../../zu/test/ZuPreprocTest.cc).

[The verifier](../../../tools/zverify/cpp.mjs) now requires repeated arithmetic
to read a variable before reporting it. The [regression](../../../tools/zverify/test/cpp.test.mjs)
covers literal-only initializers and a repeated read before and after a write.

All 44 verifier tests passed. The Zu scan covered 138 files without gaps and
reported zero repeated reads. Its 53 remaining findings were line width and
public field order.
