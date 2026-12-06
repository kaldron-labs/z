# Scoped callback-borrow suppressions

The Zm tests and benchmarks bracket each affected function or nested block
with `@z{push; disable: escaping_callback_borrow}` and `@z{pop}`. These
scopes keep borrowed state alive until their explicit joins, completions,
or unregistrations finish. The suppression around
[`benchLookup`](../../../zm/bench/zmbench.cc) ends before the thread-context
visitors. Those visitors use the synchronous
[`ZmSpecific::all` contract](../../../zm/src/ZmSpecific.hh).

The module scan reported zero callback-borrow findings across 153 files.
`ZmHeapTest.cc` passed in a separate scan with its target-specific compiler
flags. The six affected unit tests and all three benchmarks ran successfully.
