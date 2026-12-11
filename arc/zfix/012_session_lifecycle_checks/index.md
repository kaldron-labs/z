# FIX session lifecycle checks

The TCP and TLS session fixtures failed in the managed setup and native
TLS teardown scopes after the transport changes in `b95e16c3b`. The
same failure reproduced with the session binaries outside the suite
runner. The earlier ZiTest phase documents the initial reproduction.
[ZiTest verification](../../zi/033_zitest/index.md)

A stopped dial drains submitted DNS or socket work through the normal
completion path. The transport suppresses the connect-failure observer
once local stop has started. The FIX fixture now checks the callback delta
after each setup attempt. The uncanceled DNS timeout and socket refusal
each report one failure. The automatic retry still reports both failures
and later completes a FIX exchange through the reopened listener.

TLS distinguishes transport health from ownership retirement. In the
preauthentication fixture, B's peer EOF and fatal alert each retire the
bound TLS connection with `Failed` telemetry. The fixture requires that
state for B. A late client in the stop-before-bind case can observe either
peer closure during authentication or local output teardown first. The
fixture allows the corresponding terminal states only for that late peer
and requires all checked links to have released their connection. The
physical retirement, FIX readiness, exchange and stop-count assertions
continue to check that the replacement and drain complete.

The old TCP executable intermittently failed the zero-budget Logon
fixture while waiting for both FIX stop notifications. An initiator that
rejects its first Logon closes early enough to beat passive transport
readiness. The fixture now waits for both transport owners to reach their
ready callbacks before it lets the initiator submit that Logon. The
zero-budget scopes still check that admission is refused and both owners
drain. [Fixture documentation](../../../zfix/itest/README.md)

## Verification

The existing Clang debug configuration rebuilt both session binaries and
their AF_XDP counterparts. Native CTest passed all 16 kernel integration
programs with 279 TAP assertions and all 12 AF_XDP programs with 260 TAP
assertions. The AF_XDP run used a private network namespace with
`ZFIX_RUN_AFXDP=1`. Three additional runs of the TCP and TLS session pair
passed all 130 TAP assertions each through zprove.

The original `make -C zfix/itest test` entry point also passed all 16
programs and 279 TAP assertions. The change-scoped verifier reported
15 findings outside the edits and zero on edited lines.
