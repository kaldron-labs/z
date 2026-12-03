# rewrite ubuntu commit authors


## Sessions

- [2026-10-17 19-16-42](../../../transcripts/rollout-2026-10-17T19-16-42-01a14b4b-82db-7d52-8fba-7ffd549d2f10.jsonl) — Rewrite Ubuntu commit authors. Rewrote all 3 `Ubuntu` commit authors using `git-filter-repo` to `hrogers-kaldron <hrogers@kaldron.io>`. Verified working files, index, commit contents, and committer identities are unchanged. Nothing was pushed. The default is still `Ubuntu <hrogers@kaldron.io>` for both author and committer. Global `user.email` is set, but `user.name` is unset. To correct it: ```bash git config --global user.name hrogers-kaldron ```
