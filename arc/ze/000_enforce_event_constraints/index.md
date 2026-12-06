# Enforce event callable constraints

Changed the constraint-only type defaults on `ZeEvent::print` and
`ZeEvent::fn_` to defaulted integer parameters. Their existing predicates
apply whether callers use the defaults or supply explicit template arguments.
Both supported message call forms remain available. [ZePlatform.hh](../../../ze/src/ZePlatform.hh)

The Clang Debug library built and all three assertions in `ZeTest` passed.
Clang and GCC compiled both supported message signatures and verified that
explicit integer arguments still require the predicates to hold.

A fresh `zverify --module ze` scan covered eight files and reported zero
findings, errors, or coverage gaps.
