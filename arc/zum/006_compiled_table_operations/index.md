# Compiling Zum saga table operations

The daemon has 41 concrete saga payloads and 23 application tables. Each
payload used to compile its serializer and its typed database operations
together. A separate translation unit registered all 23 tables, compiling
their schema and row operations there as well.

Each saga now has a public factory header, a private state and phase header,
and a codec source. Thirteen implementation files compile related table
registrations and phase methods together. The existing idempotent request
implementation owns its table registration. The schema entry point calls
the registration functions in the original order. Database shard posts
still receive concrete lambdas with their capture packs. The Zdb account
transfer example uses the same split.
[Assignment codec](../../../zum/src/zumd_saga_assignment_add.cc) ·
[Assignment and membership table operations](../../../zum/src/zumd_membership_effects.cc) ·
[Transfer example](../../../zdb/example/zdbsaga_tables.cc)

## Clang Debug comparison

The baseline is `e41a7125`. Both sides used Clang 23.1.5 on x86-64 Linux,
the local Debug Ninja compiler flags and the same dependency headers, including the local Zfb
wire-slot optimization. Only the Zum source tree and `ZdbSaga.hh` varied. The shared `Zfb.hh`
had SHA-256 `5dc766b6aa59c1b15e007cd7fa1faf1dc69907ae56ef27abe98a8f80e74fb213`.
Each measurement compiled a full object with debug information and bypassed
compiler caches. The sweep used two compile workers. CPU seconds sum user
and system time across compiler invocations. Peak RSS is the largest
individual compiler process in each set.

The measured set includes all `zumd_saga_*.cc` files, schema registration
and every new table implementation. The admin handler, which directly
uses concrete tables, was also compiled independently.

| Measured files | Baseline CPU seconds | Split CPU seconds | Baseline peak MiB | Split peak MiB |
| --- | ---: | ---: | ---: | ---: |
| Sagas, schema and table implementations (46 → 59 files) | 873.21 | 673.74 | 3,764.3 | 1,885.6 |
| Admin caller (one additional file) | 69.22 | 66.37 | 4,213.3 | 4,214.0 |

The saga and table sources saved 199.47 CPU seconds (22.8%). Their largest
compiler process shrank by 1,878.8 MiB (49.9%). The baseline peak was
`zumd_schema.cc`. After the split it was `zumd_grants_effects.cc`. The 41
payload files alone fell from 758.00 to 347.49 CPU seconds. That subtotal
excludes the new table implementations. The admin caller still takes
4.11 GiB per compiler process, so it remains a constraint on parallel builds.

These measurements cover one full-object sweep per revision under local
Clang Debug. Whole-daemon elapsed build time and combined memory for
simultaneous jobs were outside the measurement. Per-file CPU values can
vary with host load. [Measurements by translation unit](clang_debug.csv)

## Compatibility checks

Compared with the baseline, the field declarations of all 41 payloads and
the 41 phase arrays match byte for byte, including 197 ordinary phases
and 34 repeat phases. All 23 table types, identifiers, destination members
and registration order match.

A separate Clang Debug build of the branch linked the daemon and the
Zdb example. CTest passed all 17 selected executables covering the Zum
saga catalog, payloads and runtime paths, and the Zdb saga and repeat
tests. The example completed its transfer and reported balances of 875
and 375. The source verifier reported one existing callback capture in
unchanged ZiTx.hh. It reported no failing check in the changed files.
