---
name: discovery
description: Understand existing Z code, dependencies, and directory contracts before proposing a change.
---

# Discovery and research

Follow the [shared EGM guidance](../EGM.md).

Research the existing code and dependencies before making claims about them.
Document what exists, how components interact, and actual file/line references;
keep observed behavior separate from proposed changes. Refresh evidence instead
of relying on remembered code or stale documentation. Exclude ignored files.

When directory documentation needs to be established, use:

```text
$egm-bootstrap <target-subtree>
```

Use EGM's directory contract workflow with `target_filename=EGM.md` to preserve
existing READMEs and documentation. Consult the relevant EGM contracts and verify
them against current source code.
