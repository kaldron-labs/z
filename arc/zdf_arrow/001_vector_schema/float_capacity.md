# Capacity of fixed-width columns

**Historical analysis at `190bb7f65`.** The original proposal tried
to predict how many values all encoders could fit before rollover.
The [adopted positional writer](plan.md#zdf-range-writes) lets each
series roll over normally. These bounds are no longer required.

## Double values

The [encoder](../../../zdf_db/src/ZdfDBCompress.hh#L709) XORs each value with its
predecessor. Let `lz` be the rounded leading zero count and `tz` the trailing
zero count of a nonzero XOR.

| Case | Bits written | Maximum |
| --- | --- | ---: |
| Repeat | 2 | 2 |
| More than six trailing zeros | 11 + 64 − lz − tz | 68 |
| Reused leading zero count | 2 + 64 − lz | 66 |
| Changed leading zero count | 5 + 64 − lz | 69 |

For the current [bit writer](../../../zu/src/ZuBitStream.hh#L169), the
remaining bits are `8 * (end - pos) - outBits`. Use the current position
after any [resume marker](../../../zdf_db/src/ZdfDBCompress.hh#L694).
The capacity in values is at least the smaller of the following quantities.

- `floor(remaining bits / 69)`
- [`MaxBlkCount`](../../../zdf/src/ZdfTypes.hh#L35) minus the encoder offset

A 32-row turn needs at most 2,208 free bits per double column, or 276 bytes
when byte-aligned. With 276 bytes left and one bit already used, the bound
guarantees 31 values. Finalization writes a two-bit terminator only when
it fits, as shown in [finish](../../../zdf_db/src/ZdfDBCompress.hh#L762).

I checked the arithmetic for all 2,080 possible nonzero XOR leading and
trailing zero count pairs, each of the eight previous rounded counts, and
all 32,769 free-bit counts in a 4 KiB block.

## Byte-aligned values

The [integer and decimal encoder](../../../zdf_db/src/ZdfDBCompress.hh#L364)
writes at most one prefix byte and 16 payload bytes. A repeat consumes
at most one byte. Each [delta layer](../../../zdf_db/src/ZdfDBCompress.hh#L483)
submits one difference to its base encoder, so the same 17-byte bound
applies. A 32-row range needs at most 544 bytes after any header.

For [scaled blocks](../../../zdf_db/src/ZdfDBScale.hh#L189), allow two extra
bytes if automatic scale selection can still add the tag. For resumed
blocks, count free space after the reset byte. Never deduct either twice.
Check the remaining value count separately. The bound guarantees space
only. In particular, nanosecond mode requires an exactly representable
input, and the [timestamp check](../../../zdf_db/src/ZdfDBColumn.hh#L2106)
must succeed before a range can start.

## Isolated codec check

A temporary C++ probe built with Clang 21.1.8, `-O2 -std=gnu++23 -fwrapv`
passed 8,192 cases using the existing codecs. For each length from 1 to
32 and 32 deterministic seeds, it encoded that many values within the
bound, finished the encoder, sought to the end, resumed with space for
the reset marker and a second range of the same length, then decoded and
compared both ranges.

The eight configurations were double, integer, integer delta, integer
delta-of-delta, raw decimal, automatic decimal, price decimal and
nanosecond-scaled decimal delta. This sampled codec behavior. The probe
did not exercise the proposed dataframe operations, observer safety,
failure recovery or latency.

## What to measure

The bound can be pessimistic. With 68 bits left, the bound guarantees
zero values even though 34 repeats could fit if the count limit permits.
This is one reason to leave
rollover to the encoder.

A double-only frame tests this encoder in isolation. The
[Parquet loader](../../../zdf_pq/src/ZdfPq.cc#L126) requires an event
time and [binds it as a series](../../../zdf_pq/src/ZdfPq.cc#L211).
Parquet throughput also depends on the timestamp encoder, key changes
and source ranges. A double-only test cannot establish that benefit.
