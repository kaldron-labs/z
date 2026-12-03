# dependency packaging


## Sessions

- [2026-11-03 18-35-36](../../../transcripts/rollout-2026-11-03T18-35-36-01a1a2b1-fd8c-7e02-a0ec-46d75fecee22.jsonl) — Repackage dependencies for sharing. I recommend keeping one repository and one release version, with three supported ways to use it: an installable SDK, a source release, and a contributor environment. Make dependency selection part of the build, so users install only what their chosen components require. The repository already has useful module boundaries and a good dependency inventory. The main work is turning those boundaries into a reliable installation experience. 1. Separate the consumer build from development and testing. Today, module builds commonly traverse `src test itest example interop`.
