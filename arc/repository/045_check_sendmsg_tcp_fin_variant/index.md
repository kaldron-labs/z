# check sendmsg tcp fin variant


## Sessions

- [2026-11-24 17-52-02](../../../transcripts/rollout-2026-11-24T17-52-02-01a20eaf-a61d-7511-b428-dd50e769ada2.jsonl) — Check sendmsg TCP FIN variant. On Linux, no. For TCP, use `sendmsg()` until the kernel has accepted all final bytes, handling any short writes, then call `shutdown(fd, SHUT_WR)`. This queues FIN after those bytes and leaves the read side open. TCP may put FIN on the last data segment or send it separately. Found seven more connection variables named `mx` and renamed them to `mxCxn`: three in Zutcp.cc and four in ZutcpDataTest.cc. One test double also has an `mx()` method that returns itself to simulate multiplexer dispatch. ZiTxTest.cc `git diff --check` passed. No rebuild was run.
