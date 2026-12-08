# Autobahn WebSocket tests

These tests are opt-in and require Docker and [the locked Node.js TOML tools](../../../scripts/README.md#other-utilities).
The checked-in TOML configurations are rendered as JSON in the owned report
directory before invoking Autobahn.

Fetch the pinned peer image before starting the fixtures.

```sh
. zws/interop/autobahn/image.lock
docker pull "$ZWS_AUTOBAHN_IMAGE"
```

On Linux, configure and build the interoperability client from the repository
root. The target also builds the `zws` command used by the Binance test.

```sh
cmake -S . -B ../z-ws-interop -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DZ_COMPONENTS=ws -DZ_INTEROP_MODULES=zws
cmake --build ../z-ws-interop --target zws-interop-tests zwsd --parallel 1
```

The Binance check needs access to the public WebSocket endpoint and remains
opt-in with `ZWS_BINANCE=1`.

```sh
ZWS_BINANCE=1 ctest --test-dir ../z-ws-interop -L '^zws-interop$' --output-on-failure
```

To test the Zws server, start the plain H1 echo example from the repository root.

```sh
../z-ws-interop/bin/zwsd --address=0.0.0.0 --port=9001
```

Then run:

```sh
sh zws/interop/autobahn/run-server.sh
```

To test the Zws client, start the Autobahn fuzzing server:

```sh
sh zws/interop/autobahn/run-client.sh
```

Then run the interoperability client from the repository root.

```sh
../z-ws-interop/bin/zwsautobahnclient ws://127.0.0.1:9001
```

Each runner writes reports in an owned residue directory under `Z_LOGDIR`
(or the working directory). A passing run removes its reports; a failed run
prints and retains the directory, with the newest eight failures kept.
Set `AUTOBAHN_IMAGE` to use a different image already in the local Docker cache.

The transport hub owns its receive allocator. The suite assembles and echoes
complete messages.
