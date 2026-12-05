# List iterator audit findings

The verifier matches an owning `ZmList<ZmRef<T>, ...>` as the complete
desugared type. It balances nested template arguments and checks that the
first argument is a `ZmRef` value. The regression covers aliases, nested
iterator types, pointer and reference declarations, and pointer elements.

All 46 verifier tests passed. The targeted scan of `ZmTest.cc` cleared all
three `extra_container_node` findings with full coverage.
