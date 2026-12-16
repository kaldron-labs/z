# One exact decimal type for Z

## Overview

Remove `ZuFixed` and represent exact decimal values with
`ZuDecimal` at precision 38 and scale 18. Zdf uses that type at every
decimal interface and compresses its signed 128-bit mantissa.

## Analysis

The existing decimal type already occupies 16 bytes and uses scale 18.
Lifting its 36-digit bound to 38 adds two integer digits without moving
the decimal point. A single scale gives each numeric value one mantissa
for comparison, hashing, storage and wire exchange.

A Parquet `DECIMAL(38,12)` column can contain 26 integer digits. Its
values fit the revised Z type only through 20 integer digits. File
adapters must reject values outside the supported range or fractional
precision. They can keep the original file declaration for export
without placing a scale in each Zdf series or block.

The difference between two legal mantissas can exceed signed 128-bit
range. Modular arithmetic reconstructs the same bits in both existing
delta stages, including across repeated runs. Use the compiler setting
in [Q10](goal.md#questions-and-decisions) wherever Zdf's codec is
instantiated. On rollover the next block starts with fresh predictors.
A resumed partial block restores its predictors from that block.

## Goals vs. non-goals

- Remove the former fixed type from source, reflection, files, wire
  mappings, and persisted APIs. Reuse existing decimal representations.
- Verify the larger decimal range and the widened Zdf codec across
  normal operations, block rollover, seek, and reopen.
- Keep Zdf's current series and threading design. Use fresh stores
  and regenerated bindings.

## Decisions and implementation

The [goal](goal.md#questions-and-decisions) records the revised decisions.
The [plan](plan.md) gives the file scope and verification milestones.
The [first readiness review](implementation_readiness_report.md)
covered the previous variable-scale design.
