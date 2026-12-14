# Scratch heap fallback

`ZfScratch`, `ZfScratchCp`, and `ZfScratchMv` use the schema's size and
alignment to select storage. If the aligned buffer fits within half of
the remaining stack, the scratch handle constructs in the caller's stack
frame and invokes the schema destructor at scope exit. Otherwise it uses
the schema's heap construction and release callbacks.

[Scratch implementation](../../../zf/src/ZfStruct.hh)

`ZfTupleTest` checks aligned native scratch storage and uses a counting
heap to verify runtime tuple allocation, copy, move, and release when the
requested size exceeds the stack budget.

[Tuple tests](../../../zf/test/ZfTupleTest.cc)

The Zf unit suite passed. `ZfTupleTest` passed with AddressSanitizer and
leak detection. Memcheck reported zero errors and zero lost blocks.
