# rewrite ubuntu commit authors


## Sessions

- **2026-10-17 19:16:42** — Rewrite Ubuntu commit authors. Rewrote all 3 `Ubuntu` commit authors using `git-filter-repo` to `hrogers-kaldron <hrogers@kaldron.io>`. Verified working files, index, commit contents, and committer identities are unchanged. Nothing was pushed. The default is still `Ubuntu <hrogers@kaldron.io>` for both author and committer. Global `user.email` is set, but `user.name` is unset. To correct it: ```bash git config --global user.name hrogers-kaldron ```
