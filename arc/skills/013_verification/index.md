# Implementation verification

The [verification skill](../../../skills/verify-implementation/SKILL.md) combines
implementation review and plan audits. Reviews report findings unless the
user requests fixes. [Plan audits](../../../skills/verify-implementation/SKILL.md#change-verification)
check every audit flag within the selected work and repair demonstrated
violations unless the user requests a report only.

The [skill index](../../../skills/z-skills/SKILL.md) and
[workflow list](../../../skills/README.md) route both requests to verification.
The [audit skill](../../../skills/audit/SKILL.md) still owns the repository
flags and repair procedure.
