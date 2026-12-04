# Integer sequence generation

[`ZuMkSeq__`](../../../zu/src/ZuSeq.hh) instantiates every prefix of the
requested sequence. A length-`N` request uses linear template depth and
quadratic total pack entries across those prefixes.

A temporary header overlay used Clang's `__make_integer_seq` and GCC's
`__integer_pack` to generate the same `ZuSeq` types directly. Clang 21
and GCC 15 compiled checks for lengths 0, 1, 5, and 4096 and completed
syntax analysis of [ZuMatchTest.cc](../../../zu/test/ZuMatchTest.cc).

| Syntax-only run, two trials per variant | Recursive | Builtin |
| --- | ---: | ---: |
| Clang elapsed | 4.23 s | 4.07–4.08 s |
| Clang peak RSS | 321 MiB | 285 MiB |
| GCC elapsed | 3.39–3.44 s | 3.32–3.35 s |
| GCC peak RSS | 520–521 MiB | 512 MiB |

Clang's JSON AST shrank from 3.48 GiB to 1.60 GiB. The largest top-level
declaration shrank from 1.86 GiB to 480 MiB. With the overlay, `zverify`
completed on `ZuMatchTest.cc` and reported the field-order finding at line
54.

The production generator now uses the tested builtins. The production
header passed the boundary cases with Clang, GCC, and MinGW GCC. All 42 Zu
unit tests and four downstream Zt and Zfix tests passed. Four focused Zu
tests passed with AddressSanitizer, LeakSanitizer, and Valgrind.
`zverify` completed on `ZuSeq.hh` and `ZuMatchTest.cc` without a coverage
gap and reported the same field-order finding in the matcher test.
