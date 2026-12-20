# Zdf test backends

The floating-point dataframe test moved into the Zdf unit suite as
[ZdfFloatTest](../../../zdf_db/test/ZdfFloatTest.cc). The tests that open a Zdb
store share [backend configuration](../../../zdf_db/test/ZdfTestCf.hh) and pass
a built-in memory store by default. Set both `ZDB_MODULE` and `ZDB_CONNECT`
to run the same tests against a configured backend. Use a disposable database
for persistent runs because the tests write fixture data.

The fixed-point dataframe fixture uses its own series names. The fixed-point
dataframe and standalone series tests can verify their fixtures again when
the database already contains the expected row counts.

The compression codecs report individual TAP checks. Asynchronous tests pass
their verdict and any failed expression to the main thread for TAP reporting
after shutdown. The dataframe test also checks the values returned by the
integer index.

All six tests passed with `make -C zdf test` and with a SQLite override on
both a fresh database and a repeat run. Each database-backed executable
reported a TAP failure and exited with status 1 when given either override
variable alone.
