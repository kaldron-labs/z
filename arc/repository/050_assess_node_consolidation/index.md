# assess node consolidation


## Sessions

- [2026-11-28 13-21-49](../../../transcripts/rollout-2026-11-28T13-21-49-01a22251-b249-7ac2-afa8-4e1335de7901.jsonl) — Assess Node consolidation. Yes, an npm package can bundle C++. For Z, I’d keep Autotools as the native build and adopt Node selectively. Node makes sense if you want JavaScript developers to install a Z tool or call a Z library. Rewriting the existing scripts offers a smaller payoff. The closest match I found is TypedShell. It compiles one TypeScript-like source file into standalone Bash and PowerShell scripts. Its main limitation for Z is compatibility: it targets Bash 3.2+ and PowerShell 7.4+. If you want `curl … | sh` on Linux and the built-in Windows PowerShell 5.1 on Windows, it misses both targets.
