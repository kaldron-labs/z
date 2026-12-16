# Decimal storage and scale

The [single-decimal decision](goal.md#questions-and-decisions) uses scale 18
wherever Z stores or exchanges a `ZuDecimal`. A value of `10.42` always has
mantissa `10420000000000000000`. Its source formatting or scale does not
affect its equality or ordering.

| Path | Representation |
| --- | --- |
| Memory store | The native `ZuDecimal` value and the existing decimal comparison and hashing. |
| Extension-backed PostgreSQL | Existing `zdecimal` and its array type. Keep the signed 16-byte binary payload and the extension's current decimal operators and index support. |
| Portable PostgreSQL | Existing sortable decimal `bytea` encoding, including the current vector format. Decimal scale needs no column-specific metadata. |
| SQLite | Existing ordered 16-byte decimal BLOB encoding and decimal vector format. |
| FlatBuffers and Protobuf | Existing decimal mapping through two 64-bit words, with scale 18 implicit in the selected type. |
| Zdf | Store the first and last values as decimals. Compress the signed 128-bit mantissa in each block. A block can be decoded independently at the type's scale. |

The decimal scale and interpretation of existing raw decimal words stay
the same. The valid mantissa range grows from 36 to 38 digits. The phase
uses fresh stores and generated schemas because the former reflected
fixed types and Zdf block formats are removed.

Parquet and other file formats can declare different scales. Normalize
at the adapter boundary. Retain a file's original precision and scale
in its export mapping where the adapter promises schema round trips.
Reject inputs outside the decimal range or with fractional digits that
cannot be represented exactly. Source schema metadata describes the
file and does not participate in interpreting a Zdf block.
