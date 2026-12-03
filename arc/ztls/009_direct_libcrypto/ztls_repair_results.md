# Ztls repair verification

Status: verification in progress.

The starting revision was `92423e40ac2f1585a9a73cc1705a69831a828a9d`.
The configured tree already contained local engine changes, dependent migrations,
and the untracked `ztls/test/ZtlsRawHandshakeTest.cc`. Existing work was retained.
Ztls dependency sources (`zu`, `zm`, `zt`, `ze`, `zf`, `zi`, and `zdbus`) remain
unchanged against that revision. Changes to Ztls interfaces propagate to Zquic.

## Findings and evidence

| Finding | Outcome and verification |
| --- | --- |
| 1–2 | Registration returns to Rx without waiting. A retained connection and generation identify each signing job. Repeated native provider pauses rearm readiness; retirement and registration remain inside the stop barrier. `ztlsrxpackettest` exercises two independently signalled native pauses, disconnect during registration, unrelated Rx progress, and one final release. |
| 3 | Closed by the readiness review. The registry walk remains one Rx turn, and no application callback budget was added. |
| 4–5 | Events capture TLS results, operation text, caller location, attributable OpenSSL detail, native vault errors, and owned D-Bus remote names. Deferred-error and packet tests cover producer queue changes and cross-thread delivery. |
| 6 | Certificate chains, ALPN offers, and compression offers have separate inline capacities of 16 and named heap growth. Raw handshake and PEM tests exercise N and N+1 entries; malformed trailing PEM and an `INT_MAX + 1` sparse file preserve the installed chain. |
| 7 | ALPN uses configuration-owned ranks, preserving the first duplicate and server preference. Age classifies each stanza once. Buffer tests put the preferred offer last at N and N+1; reference vectors cover unknown stanza bodies, and `stanzaArgs` covers malformed arguments. |
| 8–9 | Concrete schedule, HMAC, EC/EVP key-exchange and Fusion GCM objects use named fixed-size heaps. Pointer recovery, alignment assertions, teardown and secret clearing are preserved. Concrete fixture/example links have first-base named heaps. |
| 10 | Four plain `uint64_t` counters are grouped by their Rx/Tx writer. Byte counts measure application plaintext. Quiescent buffer tests compare payload totals, including KeyUpdate cases. |
| 11 | Removed pre-1.1, BoringSSL, obsolete AEAD and unsupported MSVC paths. The configured minimum remains libcrypto 3.5. Dynamic dependency inspection finds libcrypto and no libssl dependency. |
| 12 | Renamed owned declarations and callers together, including Zquic and numbered variadic macros. The five engine files named by the plan contain no remaining owned identifiers over 28 bytes. External OpenSSL identifiers retain their spelling. |
| 13–14 | Exposed state precedes behavior, long member types have aliases, the property entry is outside its template, and client credentials move through the owner's rvalue accessor. |
| 15 | One Tx error path preserves generation and origin. The Rx stub verifies that a stale A send reports failure while replacement B sends successfully, then a current B engine failure reports and disconnects B. Packet certificate setup is shared and handles partial cleanup. |
| 16 | SNI, ALPN and ECH assignment use length-bearing spans through their internal boundaries. |
| A1 | Contexts own growable suite arrays, populated without sentinels or redundant hub tables. Zquic applies its existing suite filter. |
| A2 | The paused fixture owns complete signing-input and algorithm spans in named builtin arrays sized from the engine bounds. |
| A3 | File loads and saves share `FileData`; map lookups replace `FilePick`. Vault tests cover duplicate keys and malformed aggregate entries. |
| A4 | The HTTP example appends request components directly and checks framework file operations. A local TLS server verified exact request bytes, header and binary output, usage diagnostics, and output-open failure. |
| A5 | Removed the formatter, thread-local string wrapper and dead bignum error macros. Events retain original values until rendering. |

## Verification environment

Linux x86-64, Clang 21.1.8, OpenSSL libcrypto 3.5.5, reference age v1.3.2.
The main configuration uses Clang ASan, including leak detection. A separate
source copy at `/home/ubuntu/src/z-ztls-valgrind-20261120` is configured through
`z.config -c -L -P`, followed by top-level `make clean` and `make -j8` for
non-ASan release verification and Valgrind. A source hash comparison found no
differences between the two copies.

## Results

- Top-level ASan build and the four required suites: pending.
- Native repeated-pause, stale/current Tx generation, and error ownership/location
  checks: passed under ASan.
- Reference age round trips: passed in both directions for X25519, hybrid,
  SSH RSA, SSH Ed25519 and scrypt; recovered bytes matched exactly.
- HTTP client example request/output/diagnostic checks: passed.
- Release build and Valgrind: pending.
- Windows credential runtime checks: unavailable on this Linux host.
- Independent Linux Secret Service interoperability: passed against GNOME
  Keyring 50.0, privately extracted with its two missing libraries under
  `/tmp/ztls-repair-keyring`. Installed packages and frozen Ztls dependencies
  were not changed. Run with `PATH=/tmp/ztls-repair-fixture:$PATH` to select the
  private daemon wrapper.

Memcheck of the optimized system libcrypto reports an uninitialized-value
branch in `EVP_DecryptFinal_ex`. A standalone EVP-only reproducer with fully
initialized input and ciphertext reproduces it without Ztls; neither run loses
memory. The packet/Fusion test passes Memcheck with `OPENSSL_ia32cap=0` (zero
errors and zero lost blocks). The full Memcheck run will use that portable
OpenSSL path without suppressions. The optimized provider path remains covered
by native ASan tests; its Memcheck result is a separate dependency limitation.
Reproducer and logs: `/tmp/ztls-repair-openssl-repro.cc`,
`/tmp/ztls-repair-openssl-repro.log`, and
`/tmp/ztls-repair-valgrind-fusion-c.log`.

Build and test logs and the source manifests are retained under
`/tmp/ztls-repair-*`. This report does not treat pending or unavailable checks as
passing results.
