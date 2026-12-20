# ZdfDB examples

Configure with the example role enabled, then build the module's example target.

```sh
./zconfig.sh --build debug --components df_db --example-modules zdf_db
cmake --build build/clang-debug --target zdf_db-examples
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

`zdfprojection` searches the sequence index with the signed 128-bit key
`int128_t{20}`. It selects price and quantity into a
`ZfVTuple` and reads them as `Float` and `UInt64` for the matched row
and one subsequent append.

```text
102.5 7
103.5 8
```

`zdfimport` declares two UTC timestamps using `ZuDateTime` and the `DateTime` field code. The event column is indexed, and
the source column can move backward. Run without an
epoch to scan for the minimum timestamp and reopen the file for the write pass.
An explicit ISO UTC epoch enables a single pass. Both fields must be at or after the epoch.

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

Empty input prints `no tuples`. A timestamp error identifies the input record.
A conversion error from the table also identifies its field.
