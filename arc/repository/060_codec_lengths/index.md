# 64-bit codec lengths

Hex sizing and conversion use `uint64_t`, matching the Base32, Base64,
Base64URL, and percent codecs. Base32 and Base64 sizing compute complete
groups and their remainder separately, so the intermediate arithmetic fits
when the final result is representable.

[Binary quoting](../../../zt/src/ZtQuote.hh), formatted byte fields, and
[case conversion](../../../zt/src/ZtCase.hh) keep sizes through allocation
with [ZtScratch](../../../zt/src/ZtScratch.hh). JSON, CSV, CLI, URI, and
TOML carry span lengths without narrowing. Scanner APIs with a negative
failure sentinel use signed 64-bit offsets. Single-character values and
bounded per-character widths retain their existing types.

All 22 selected tests passed in both Clang debug and AddressSanitizer builds.
Four codec and formatting tests passed Memcheck. Clang syntax checks also
passed for the selected HTTP, REST, telemetry, TLS vault, and management
translation units.
