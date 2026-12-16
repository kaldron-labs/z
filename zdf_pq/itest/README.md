# Zdf Parquet persistence tests

The integration suite creates native frames through Zdf, saves both
after reopening SQLite in another process, imports the saved files in a
third process, and reopens the imported frames in a fourth. It needs the
SQLite store and ZdfPq. AAPL has a USD constant, and MSFT has only its ID
and series.

The native scenario attempts to export an integer wider than INT64 to an
existing output path. The operation must fail, and the following import
must still read the prior file.

Set `ZDF_PQ_AAPL` to the absolute path of the pinned AAPL file to also test
its 846-row import and export across processes. A typed scan checks the
imported timestamps, signed counts and all five scale-18 decimal columns
against a checksum computed independently from the pinned file. Verify the
download SHA-256 against the [fixture mapping](../../arc/zdf/006_parquet/mapping.md).

```sh
./zconfig.sh --non-interactive --components df_pq --integration-modules zdf_pq
cmake --build build/clang-release --target zdf_pq-integration-tests
ZDF_PQ_AAPL=/path/to/AAPL.parquet ctest --test-dir build/clang-release \
  -L '^zdf_pq-integration$' --output-on-failure
```

The tests use a private SQLite file under their CTest working directory and
remove it after the scenario.
