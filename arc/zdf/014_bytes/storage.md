# Direct-series storage measurements

## Serialized Zdb records

[ZdfOpenFailureTest](../../../zdf_db/test/ZdfOpenFailureTest.cc) counted the latest
committed record for each byte-index header and its matching payload after
the writer stopped. For each of the three four-byte workloads, all four write
policies produced the same 58,752 serialized bytes. The series record used
72 bytes, the 15 index records used 720 bytes, and payload records used
57,960 bytes. Of that payload total, 57,344 bytes were framed data. Total
record overhead was 1,408 bytes. No dictionary records were written.

The matching [phase 011 symbol workloads](../011_strings/index.md#storage-and-memory)
used the following serialized record totals. These figures exclude the
replication envelope and backend storage overhead.

| Four-byte workload | Phase 011 symbol records | Phase 014 direct records |
| --- | ---: | ---: |
| One repeated value | 420 | 58,752 |
| Two alternating values | 8,576 | 58,752 |
| 8,192 distinct values | 381,536 | 58,752 |

## SQLite file growth

[ZdfPersistenceTest](../../../zdf_db/itest/zdfpersistencetest.cc) ran each workload
and policy in its own initialized SQLite database. It matched each block
header with its payload by series ID and block number, checked the stored
entry tags and lengths, drained all saves, and closed the database before
measuring the main file. The empty database used the same configuration and
shutdown procedure. Its file was 139,264 bytes.

Each four-byte workload appended 8,192 values. The inputs were repeated
`XNAS`, alternating `XNAS` and `ARCX`, and distinct decimal strings from
`1000` through `9191`. Under every policy, all entries used tag zero.
Each workload occupied 57,344 framed bytes in 15 blocks. Each SQLite file
was 204,800 bytes, an increase of 65,536 bytes over the empty database.

The long workload appended 256 copies of a 4,093-byte value filled with
`A`. Every encoded policy shrank each value. SQLite growth includes file
pages and is measured relative to the empty database.

| Write policy | Used block bytes | Blocks | SQLite bytes | SQLite growth |
| --- | ---: | ---: | ---: | ---: |
| Raw | 1,048,576 | 256 | 1,368,064 | 1,228,800 |
| LZ4 | 11,264 | 3 | 155,648 | 16,384 |
| Snappy | 50,944 | 13 | 192,512 | 53,248 |
| Zstandard | 5,632 | 2 | 143,360 | 4,096 |
