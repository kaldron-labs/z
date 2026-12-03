# dump gtags indexed files


## Sessions

- [2026-11-18 15-27-15](../../../transcripts/rollout-2026-11-18T15-27-15-01a1ef44-f295-7201-88cf-eb65a319b21a.jsonl) — Dump GTAGS indexed files. Run this from anywhere inside the indexed project: ```bash global -P ``` That lists indexed source-file paths. To include indexed non-source text files as well, use: ```bash global -Po ``` To save the list, run `global -Po > indexed-files.txt`. For absolute paths, add `-a`. After excluding common C++ extensions, the index contains 38 files in these categories: | Type | Count | Examples | |---|---:|---| | FlatBuffers schemas (`.fbs`) | 17 | `zdb/interop/dbmsg.fbs` | | Headers (`.h`) | 9 | `config.h`, `zu/src/zu_bitmap.h` | | SQL scripts (`.sql`) | 8 | `zdb_pq/ext/test/sql/init.sql` | | C source…
