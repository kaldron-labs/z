# Friend member access

Moved thread invocation and joining into `ZmThreadContext` and singleton
teardown traversal into `ZmGlobal`. `ZmThread::join()` preserves the native
POSIX error result. A Linux regression test checks the self-join result
and then joins the worker from the calling thread.

Heap tests use private member functions compiled under `ZmHeap_TEST` to
set fixture bounds and inspect free lists, lookup buckets and manager
entries. The tests retain their original assertions and interleavings.

Focused `zverify` scans, including one with `ZmHeap_TEST` enabled, found no
remaining `friend_member_access` findings. `ZmThreadExitTest`,
`ZmHeapTest` and `ZmAllocatorTest` passed in debug, with AddressSanitizer
and leak detection, and under Valgrind Memcheck on Linux.
