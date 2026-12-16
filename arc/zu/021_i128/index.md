# 021 · 128-bit decimal arithmetic and Zdf series

[Implementation plan](plan.md) · 2026-12-15

Remove `ZuFixed` throughout Z and use `ZuDecimal` at precision 38
and scale 18. Zdf uses decimals end to end for exact decimal series and
compresses signed 128-bit mantissas. Zdf and its dependents compile with
`-fwrapv` through CMake and pkg-config. The existing series and predictor
design continues to govern block rollover and resumed append.

[Goal and decisions](goal.md) · [Concepts brief](concepts_brief.md) ·
[Storage contract](storage.md) · [Verification](verification.md)

The [file inventory](implementation_files.md) sets the initial scope
for implementation. The [readiness review](implementation_readiness_report.md)
and [resolution report](goldfish_review_report.md) cover the earlier
[variable-scale plan](reviewed_plan.md).
