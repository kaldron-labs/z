# heap test output


## Sessions

- **2026-11-30 00:27:18** — Fixed the spurious output from interactive `make test` in `zm/test`. `ZmHeapTest` still verifies both expected aborts and silences their assertion messages in Linux debug builds. Dropped the autostash containing the two obsolete Makefile edits. The `zquic4` stash is still present.
