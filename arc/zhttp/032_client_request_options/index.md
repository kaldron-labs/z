# Client request options

The [HTTP utility](../../../zhttp/util/zhttp.cc) prepares one method, header
list and bounded body for the workload. Each request borrows that state
until the client stops. The generated PUT workload keeps its typed record
and echo checks. A Tx timer limits submission frequency across jobs and
drains before shutdown. See [usage](../../../zhttp/util/README.md#client-requests).

Aligned the client and server option tables and member declarations.

## Verification

The Clang network build passed zhttpapptest and zhttpmultirequesttest.
The [Node peer](../../../zhttp/itest/http-app-probe) checked request
bytes, header defaults, rejection of malformed options and pacing.
The [application driver](../../../zhttp/itest/zhttpapptest.cc) exercised
custom JSON PUT over H1, H2 and H3 on IPv4 and IPv6. Both documented
commands worked against the Zrest echo server. Interrupt and timeout
checks stopped a pending hourly timer. Node lint passed and Vitest
reported 147 passes and one skip.

The change audit found no utility alignment violations. Each in-flight
request still needs its own named-heap queue node. The allocation warning
now points inside the bounded submission loop. Existing server forwarding
arrays and transitive headers retain unrelated findings.
