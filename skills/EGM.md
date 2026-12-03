# EGM guidance for Z

Use the installed Elephant-Goldfish Model (EGM) plugin for requirements, design,
planning, and document review. The Elephant keeps the project context and drafts;
Goldfish reviewers receive the document and selected evidence in fresh conversation
contexts. The author resolves trade-offs and approves the plan. This library adds
Z-specific constraints and the detailed [implementation audit](implementation-audit/SKILL.md); use EGM's
workflows, templates, and review standards for the rest.

Invoke skills in Codex with `$egm-...` as shown in the individual prompts (or select the corresponding
skill in the skill picker). These are chat invocations, not shell commands.
Read the installed skill's `SKILL.md` and its `docs/codex.md` integration guidance;
discover their locations from the skill inventory rather than hard-coding a cache
version. Preserve EGM's readiness, section approval, and resolution gates.

Goldfish reviews must use fresh subagents: in Codex, set `fork_turns: "none"`
(or `fork_context: false` where that is the available schema). Give reviewers
explicit persona, standard, target, and supporting-source paths. Do not supply
the drafting conversation or simulate independent reviewers in the parent context.
Wait for completed reviews; report unavailable isolation or incomplete reviews.

Paths in prompts are relative to the repository root. Read `AGENTS.md` and the relevant
repository and module guidance before work. Planning is research and document
editing only; implementation begins after the plan is approved.

Sources: the installed EGM skill instructions and
[upstream EGM](https://github.com/google/elephant-goldfish-model), especially its
[Codex integration](https://github.com/google/elephant-goldfish-model/blob/main/docs/codex.md).
