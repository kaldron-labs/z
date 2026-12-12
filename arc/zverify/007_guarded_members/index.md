# Guarded member alignment

The [style guide](../../../docs/style.md#members-guarded-by-a-lock) documents
the two-column shift of both type and declarator under a lock. The
[checker](../../../tools/zverify/syntax-rules) recognizes lock types ending in
`Lock` or `Mutex` and members named `lock` or `mutex`, including the `m_`
prefix. It uses the type indentation to check the declarator independently.
Cache-line alignment belongs on its own line immediately above the lock.
The [tests](../../../tools/zverify/test/cpp-test) include pointers, inline
records, unguarded members and inconsistent indentation.

The 140-file scan dropped from 80 to 76 findings. The four cleared findings
were in ZmBackTracer, ZmList and ZmRBTree. The style guide passed all seven
checks. Lint passed and Vitest reported 134 passes and one skip.
