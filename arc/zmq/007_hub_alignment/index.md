# Hub cache-line alignment

[Hub](../../../zmq/src/Zmq.hh) uses the platform cache-line size for
the session, queue and pending groups. Blank lines separate related
operations in the public and private interfaces.

The [style guide](../../../docs/style.md#cache-line-alignment) and
[zverify](../../../tools/zverify/syntax-rules) extend the lock placement
rule to data members generally. The [fixtures](../../../tools/zverify/test/cpp-test)
cover hard-coded alignment, placement, indentation and unrelated uses.
