# Zdf examples

Configure with the example role enabled, then build the module's example target.

```sh
./zconfig.sh --build debug --components df --example-modules zdf
cmake --build build/clang-debug --target zdf-examples
```

All four executables start and stop a private memory store.

```sh
build/clang-debug/bin/zdfread
build/clang-debug/bin/zdffollow
build/clang-debug/bin/zdfprojection
```

`zdfread` prints two values from its three samples and the continuation offset.

```text
10 20 next=2
```

`zdffollow` prints replay, the handoff, the live append, and stop completion.

```text
10
20
caught up
30
stopped
```

`zdfprojection` finds sequence 20 and prints price and quantity for its
matched row and one subsequent append.

```text
102.5 7
103.5 8
```

`zdfimport` loads UTC event and source times. Its synthetic time index uses
event time, and the declared source time can move backward. Run without an
epoch to scan for the minimum timestamp and reopen the file for the write pass.
An explicit epoch enables a single pass.

```sh
cat >/tmp/zdf-timestamps.csv <<'CSV'
event,source
2001-01-01T00:00:00.000000100Z,2001-01-01T00:00:00.000000080Z
2001-01-01T00:00:00.000000250Z,2001-01-01T00:00:00Z
CSV
build/clang-debug/bin/zdfimport /tmp/zdf-timestamps.csv
build/clang-debug/bin/zdfimport /tmp/zdf-timestamps.csv 1970-01-01T00:00:00Z
```

Both runs print the reconstructed event and source times in input order.

```text
2001-01-01T00:00:00.0000001Z 2001-01-01T00:00:00.00000008Z
2001-01-01T00:00:00.00000025Z 2001-01-01T00:00:00Z
```

Empty input prints `no rows`. Invalid or unrepresentable timestamps report
the one-based data row and field name.
