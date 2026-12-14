# 64-bit semantic versions

[`ZuSemVer`](../../../zu/src/ZuSemVer.hh) and
[`Z_VERSION`](../../../zu/src/ZuLib.hh) pack major, minor and patch into
three 21-bit fields. Each accepts values from 0 through 2,097,151. The high
bit stays clear. Numeric construction masks each field independently, while
text scanning rejects overflow and preserves the previous value.

[Ztc telemetry](../../../ztc/README.md) now carries the packed value as a
64-bit unsigned integer. Rebuild all peers together. The earlier 32-bit
decimal encoding is incompatible.

The [Zu tests](../../../zu/test/ZuSemVerTest.cc) cover packing, ordering,
scanning, hashing and printing. The [Ztc schema test](../../../ztc/test/ZtcSchemaTest.cc)
round-trips a version with bit 62 set through the wire view and object loader.
The [Zdash test](../../../zdash/test/ZdashTest.cc) checks the displayed version.
