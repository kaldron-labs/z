# Initial zoom out review

## Architecture and policy

- **F02 · Withdrawn.** Queue saturation with an already-backed send is expected. [Queue-credit test](zutcp/test/ZutcpDataTest.cc#L3019)
- **Major — F07.** Native error detail is lost at AF_PACKET scalar send, but the published packet interface explicitly specifies `Zu::IO::Result` for both scalar operations. `txReady()` reads readiness and lease state without a syscall. Distinguish the concrete errno loss from the wider API policy conflict before recommending an ABI change. `findings.md:27`, `zpkt/INTERFACE.md:183–196`, `zpkt/afp/ZpktAfpNif.cc:463–474,503–533`.
- **Major — F09.** The I/O policy accepts owner-only functions whose execution is otherwise guaranteed. The packet interface assigns these entry points to their callers’ Rx and Tx owners. A missing backend assertion alone does not establish off-owner use. Separately, route setup occurs before readiness publication. `findings.md:31`, `docs/IO.md:86–94`, `zpkt/INTERFACE.md:132,183,242–244`, `zutcp/src/Zutcp.cc:594–599`.
- **Major — F03.** An outer UDP send budget alone cannot guarantee fairness. One failed datagram can trigger repeated immediate callback invocations inside `sent()`. Successful completion can enter the equivalent framework loop in `executedSend()`. Distinguish the datagram budget from the callback contract when proposing a remedy. `findings.md:19`, `zutcp/src/ZutcpUDP.cc:325–340`, `zi/src/ZiMultiplex.cc:2440–2442`.
- **Nit — F08.** Link-reference churn occurs on full consumption of a queued range and only for stream implementations overriding `txDequeued_` with a configured link. Partial consumption and the default implementation skip it. `findings.md:29`, `zquic/src/ZquicStream.hh:505–520,802`.
- **Nit — F15.** The length-only operation already exists. `Pkt::writeLong()` itself calls `Pkt::longHdrLen()`. Name this reusable API in the recommendation. `findings.md:45`, `zquic/src/ZquicPacket.cc:270,329`.
- **Nit — F26.** The existing Zpkt transaction helper accepts link replies of type `RTM_NEWLINK`, while Zutcp expects `RTM_NEWROUTE` and neighbor responses. The common helper would need a broader reply contract before reuse. `findings.md:69`, `zpkt/src/ZpktNif.cc:145`, `zutcp/src/ZutcpIP.cc:112–116`.

I read the Zoom Out reviewer instructions and standard, the full audit, repository and module guidance, and inspected the linked evidence for F01–F09 and selected later findings. I enumerated and loaded the 71 existing linked workspace files and searched for reusable header-sizing, callback, teardown, and netlink paths. This was a read-only static review.

## Inventive catalyst

Read the Inventive Catalyst persona, the full `findings.md`, and all 71 distinct linked workspace files. I inspected the relevant code and policy passages for the following findings. No files changed.

- **Withdrawn — multicast delivery scheduling.** The review accepts the existing delivery behavior.
- **Withdrawn — live unicast UDP route-cache misses (A2).** The existing route and static-neighbor lookup is accepted.
- **Nit — flag 116 coverage.** The report identifies the embedded `EndpointIndex` and its explicit local mandate. The adjacent `UdpBindings` member also derives from `ZmHash`, and the cited mandate specifically names `EndpointIndex`. Give the UDP table its own disposition. A `ZmRef` for the table can preserve intrusive endpoint nodes and Rx-local mutation but adds one allocation and one indirection per mux. Evidence: `zutcp/src/Zutcp.hh:556`, `:615`, `:616`, `zutcp/GUIDELINES.md:48`, `docs/AUDIT.md:116`.

No false compromise detected.
