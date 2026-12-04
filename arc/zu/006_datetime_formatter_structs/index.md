# Date/time formatter state structs

[`ZuDateTime.hh`](../../../zu/src/ZuDateTime.hh) now declares the CSV, FIX,
ISO, ASN.1 UTC, and ASN.1 Generalized formatter state as public structs.
The print functions use the renamed fields directly. The `tzOffset()`
setters still reset their caches, and CSV retains its `pad()` accessors.
A repository search found no additional users of the former member names.

All 42 Zu unit tests and the downstream `ZtDateTest`, `ZtDateFixTest`,
`ZfixCodecTest`, and `ZfixFrameTest` passed. Valgrind passed on
`ZuTimeTest` and a smoke check covering all five formatters. The focused
Zu, Zt, and Zfix tests passed with AddressSanitizer and LeakSanitizer.
`zverify` passed for `ZuDateTime.hh` and reported existing findings in
included headers.
