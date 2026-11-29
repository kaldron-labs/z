# `zdbus` interoperability tests

On Linux, install the `dbus-1` development package and configure with
`-DZ_INTEROP_MODULES=zdbus`. Build `zdbus-interop-tests` and run the
`zdbus-interop` CTest label. The TAP driver launches the private-bus fixture and the
libdbus reference peer. It checks calls, returns, structured named errors,
signals, routing headers, signatures, and reply-serial correlation in both
native-client/libdbus-service and libdbus-caller/native-service directions.
It also starts the reference peer in standalone subscriber mode to verify a
native-service signal's sender, serial, routing headers, signature, and body.
The complex payload covers a nested struct, an array, an `a{sv}` map, and a
variant in both directions. The native client also verifies that a mismatched
reply signature is a typed-dispatch fault and that an undeclared named error
retains its name and validated body for dynamic handling.
The TAP driver skips only when `dbus-daemon` is absent from `PATH`; a present
daemon or peer that fails to start remains a test failure.
Children are waited through pidfd readiness with bounded escalation to
`SIGKILL`; failure to reap is a test failure. The test never polls or sleeps
for protocol completion.
