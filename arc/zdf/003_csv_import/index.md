# Typed CSV import

[zdfimport](../../../zdf_db/example/zdfimport.cc) uses two ZuTime fields and
[ZiCSV](../../../zi/src/ZiCSV.hh) for file reads. [ZfCSV](../../../zf/src/ZfCSV.hh)
uses ISO scanning and printing on fields marked `CSV::ISO`. Unmarked
fields retain the default CSV date syntax. Short rows use field defaults
for missing cells.

At EOF ZiCSV supplies the delimiter for a pending row and reports a malformed
record if the reader still cannot consume it. The normal read loop is unchanged.

[ZfCSVTest](../../../zf/test/ZfCSVTest.cc), [ZiCSVTest](../../../zi/test/ZiCSVTest.cc)
and the example passed with the debug build flags and existing libraries.
Temporary committed copies of ZfStruct.hh, ZfbReflect.hh and ZdbMemStore.hh
isolated unrelated edits after the working tree build failed in ZfStruct.hh.
Both epoch modes covered documented data, CRLF, omitted final newline, empty
and header-only input, invalid and missing timestamps and an unfinished quote.
