# Hub readiness enum

[`HubdState`](../../../ztc/src/ztchub_daemon.hh) uses `ZtEnumNS` with
`int8_t` state storage and the existing `Down` and `Up` values. The
[daemon implementation](../../../ztc/src/ztchub_daemon.cc) defines the
generated name lookup with `ZtEnumImplNS`.

The [enum checker](../../../tools/zverify/cpp.mjs) now detects an authored
unnamed enum with a fixed underlying type. Its
[regression](../../../tools/zverify/test/cpp.test.mjs) covers both colon
spellings, a plain unnamed enum, and a qualified enum type reference.
