# Constructibility helper name

[`ZuLib.hh`](../../../zu/src/ZuLib.hh) uses `ZuIsConstructible_NonComp`
for the primary helper template, its partial specializations, and the
default constructibility dispatch. The probes and public trait behavior
are unchanged.

All 42 Zu unit tests passed. Direct constructibility probes compiled with
Clang and GCC. `ZuInspectTest` passed under AddressSanitizer,
LeakSanitizer, and Valgrind, and `zverify` reported no findings on the
updated header.
