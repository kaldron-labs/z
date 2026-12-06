# Remaining verifier findings in Zt

Moved public data ahead of methods in the bitmap storage and array test
fixtures, gave file-local test symbols internal linkage, and shortened two
test names. Reflowed the hex-dump expressions and verified that the two
split demangler strings produce identical regular expressions.

The [singleton suppression](../../../zm/src/ZmSingleton.hh) is on the
lookup inside `ZmStatic`. Its factory lambda supplies the specialization,
so each regex call site still has its own cached compiled pattern and
platform cleanup policy.

The full 48-file Zt scan reported zero findings and zero coverage gaps.
All 17 Zt unit tests passed.

A follow-up restored the original `ZtREGEX` calls in the demangler. The verifier now excludes the stringified pattern literal from its column count. [ZtDemangle.cc](../../../zt/src/ZtDemangle.cc) · [Source layout](../../../docs/style.md#multiline-layout)
