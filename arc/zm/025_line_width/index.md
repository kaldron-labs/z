# Line width

Wrapped the 61 lines flagged by `zverify` across five Zm files. The library
changes preserve the disabled diagnostic statements. The test changes wrap
the existing assertions, calls, and output.

The 154-file module scan and the focused runs for its two Clang coverage
gaps reported zero `line_width` findings.

`ZmHeapTest`, `ZmLHTest`, `ZmRBTest`, and `ZmTest` passed in debug and under
AddressSanitizer.
