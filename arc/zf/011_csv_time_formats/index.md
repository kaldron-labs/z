# CSV time formats

[ZfCSV](../../../zf/src/ZfCSV.hh) resolves a field's time format at compile
time for reading and writing. The default keeps the existing CSV scanner
and printer. [The CSV guide](../../../zf/README.md#csv) describes ISO, FIX,
Unix units and custom policies. [The importer](../../../zdf_db/example/zdfimport.cc)
uses ISO for both timestamps.

Unix conversion uses integer nanoseconds so that 19-digit timestamps and
negative fractional seconds survive a round trip at full precision.
[ZfCSVTest](../../../zf/test/ZfCSVTest.cc) covers mixed formats, invalid
input, nulls, range and output precision.

ZfCSVTest, ZfVectorTest, ZiCSVTest, the 16 importer checks and targeted
zverify passed. [The isolated debug build](../../zdf/003_csv_import/index.md)
used committed copies of three unrelated headers because the working tree's
ZfStruct.hh has unresolved types.
