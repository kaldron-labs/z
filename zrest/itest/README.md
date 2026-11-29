# zrest interoperability tests

For an out-of-source CMake build, the native endpoint suite is independent of
the Go peers:

```sh
cmake --preset gcc-release -DZ_INTEGRATION_MODULES=zrest
cmake --build --preset gcc-release --target zrest-integration-tests -j8
ctest --preset gcc-release -L '^zrest-integration$' --output-on-failure
```

On Linux, the interop role builds and runs the Go matrix. Populate the Go
module cache explicitly before building it:

```sh
(cd zrest/interop/go && GOTOOLCHAIN=local go mod download)
cmake --preset gcc-release -DZ_INTEROP_MODULES=zrest
cmake --build --preset gcc-release --target zrest-interop-tests -j8
ctest --preset gcc-release -L '^zrest-interop$' --output-on-failure
```

`make -C zrest/itest test` runs `zrestendpoint` and `zrestmatrix`.
`zrestendpoint` exercises the reusable REST client and server on localhost
HTTP/1.1, HTTP/2 and HTTP/3. It checks fixed JSON/raw request and response
round trips, streamed JSON/raw uploads and responses, retry-limit failure,
deferred H1 ordering, independent H2/H3 streams, declared errors, redirects,
fixed-length and streamed SSE delivery, client stop during a partial event,
late off-shard duplicate completion, shutdown, same-object endpoint reuse,
and bounded admission; run it
directly as `./zrest/itest/zrestendpoint`. `zrestmatrix`
supervises the C++ and Go clients and servers over verified localhost TLS.
The endpoint test also snapshots REST heap allocations and scheduler enqueues
around one healthy H1 ping.
The Go tool and pinned Go module dependencies are required for the full matrix;
without Go the driver reports a TAP skip.

The driver emits its twelve cases through `ZuTest` in a matrix subtest.
Child diagnostics use `ZuTestUtil::log`; `-q` or the test harness suppresses
them. Intentional whole-program skips emit a manual TAP skip plan.

The example separates the OAuth roles even when one process hosts both server
roles:

```text
external user agent -> authorization server (`zrestd` or Go server)
native client       -> discovered token and revocation endpoints
native client       -> `/api/ping` resource server with a bearer token
```

The `ping` application has issuer `/oauth2/ping`. Both `zrest-native` and
`zrest-go` are public clients of that issuer and obtain tokens for the same
`/api/ping` audience. Discovery starts at
`/.well-known/oauth-authorization-server/oauth2/ping`; the advertised OAuth
endpoints are beneath `/oauth2/ping/v1/`. Authorization uses an external
headless user-agent fixture, an ephemeral loopback callback, authorization code
plus PKCE `S256`, and issuer validation. The native clients never receive the
demonstration user's password.

Build the complete `zrest` module first so `zrest/example` and
`zrest/interop/go` contain their peer executables. The matrix generates a
temporary certificate, uses isolated loopback ports, and applies the same
15-second failure deadline to every case.  It terminates child processes on
failure and retains temporary files only for failure diagnosis.  It covers both
C++/Go client-server directions, token expiry and refresh rotation, concurrent
and fractionally paced pings, revocation, and negative OAuth and bearer-token
cases. Its twelve cases also force HTTP/2 and HTTP/3, exercise raw HTTP/1.1
authority handling and transport-scheme rejection, prove isolation between two
active application registrations, and verify deterministic reclamation with
each in-memory state limit reduced to one.

For a manual C++ run, start `zrest/example/zrestd` with a localhost certificate,
then run `zrest/example/zrest` with the exact issuer and resource URLs, the CA
path, and a browser command. `zrest/itest/zrestua` is suitable as that command
for deterministic local testing.

This is an educational authorization server. Its in-memory users, grants,
tokens, sessions, and signing key are intentionally lost on restart; it is not
a deployable identity service.
