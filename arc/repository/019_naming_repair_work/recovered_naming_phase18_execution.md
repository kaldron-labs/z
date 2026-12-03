# Phase 18 execution

The first complete `zdash test` run passed the GTK module fixture (1 TAP test)
and failed its OAuth driver after a 30-second timeout on the first real client
run. The loopback issuer received no parsed HTTP request.

Fresh isolated reproductions and root-run sudo-GDB observations established:

- Client and pool startup completed, the posted Tx callback ran, and the request
  was admitted. Rx/Tx scheduler IDs were 1/2 and the native destination port
  matched the disposable issuer.
- The request reached HTTP/1 TCP Sending; the native connection was established.
  The operation had sent=true, operation-valid=true, Tx Complete, headers/final
  committed, and an active response parser, while no GET reached the issuer.
- The consumer registered generic `ZiTxBuf` output backing. HTTP's TCP profile
  requires `Transport_::TCPHeader`, whose descriptor fields extend that node;
  treating generic backing as this type reads unconstructed state and overlaps
  serialized request storage. The TLS profile also supplies its own buffer types.
- Root ran the baseline through `libtool exec valgrind --track-origins=yes`.
  Memcheck reported uninitialized values in TCPProtocol::startTCP and associated
  TCPHeader handling, with allocation origins in the generic
  ZiIOBuf_HeapID/IOBufBuiltinAllocator for ZiTxQueue::Node. This directly confirms
  the supplied backing violates the native HTTP allocator contract.

The scoped repair in `zdash/src/zdash_oauth.hh` registers the Rx/Tx allocator
Buf/Size/MaxSize/Align/Heap types supplied by NativeTraits for TCP and TLS, as
already used by the working Zum HTTP consumer. It preserves both native protocol
profiles and uses their established storage/pooling. No frozen library source
was modified. No additional rename targets were discovered in this excluded
rename owner.

The existing OAuth fixture supplies the meaningful regression: discovery,
renewal deadlines, repeated refresh-token rotation, renewal rejection, and Vault
reuse across processes. The module target also exercises the mapped GTK test and
full live telemetry integration using a fresh SQLite store and Xvfb.

Rebuild, post-fix runtime tests, post-fix Memcheck and final residue cleanup are
pending. The recorded baseline failure is not a passing Phase 18 result.
