# OpenPGM facility replacements

These lists apply to the production import of OpenPGM 5.3.128 at
`cd3456a5c437bb542d9af2a37778ec7941dc05a5`. Names refer to the pinned
source before the stage 4 rename. The [source survey](source-survey.md)
covers the full import and expands the symbol families named here into
individual declarations. Use the [implementation plan](plan.md) for
the stage order, files and handoffs. A row that replaces part of a routine
states what remains PGM-specific.

## 5. Adopt Zu

| Pinned OpenPGM symbols and callers | Z facility | Migration and invariant |
| --- | --- | --- |
| `pgm_byteswap16`, `pgm_byteswap32`, `pgm_htonl`, `pgm_htons`, `pgm_ntohl`, `pgm_ntohs` and `PGM_BYTE_ORDER` in `byteorder.h`, `endian.h`, `source.c`, `receiver.c` and `packet_parse.c` | `ZuBigEndian` and `ZuIntrin::bswap` | Make existing 16- and 32-bit wire fields typed network-endian values. Use explicit swaps only where a checksum or native representation calls for them. Preserve layout, alignment and every wire byte. Remove the port's endian probes after the last user moves. |
| `_pgm_popcount` in `source.c` and `pgm_power2_log2` in `math.h`, used in `rxw.c` and `txw.c` | `Zu_popcnt32` and `ZuIntrin::ctz` | Replace the ACK-mask population count and compute the transmission-group shift from the validated nonzero power-of-two size. A group size of one yields a shift of zero. |
| `pgm_nearest_power`, `pgm_spaced_primes_closest` and `SIZE_OVERFLOWS` | `ZuIntrin::log2` and the overflow intrinsics in `ZuIntrin.hh` where generic arithmetic survives | Remove the growth and prime helpers when `ZmCondition`, Zm hashes and Zt strings take over. Keep any remaining size arithmetic checked at the allocation boundary. `ZuIntrin::log2` rounds up and has a different result at one from `pgm_power2_log2`. |
| `pgm_int_equal`, `pgm_int_hash`, `pgm_str_equal`, `pgm_str_hash`, `pgm_tsi_hash`, `pgm_tsi_equal` and `pgm_gsi_equal` | `ZuCmp` and `ZuHash` on typed values or byte spans | Compare the exact GSI and PGM port of a TSI. Keep the byte representation and capture-visible identifier unchanged. Use the existing typed comparison and hash policies in the Zm table. Delete unused callback families with the old table. |
| `PGM_LIKELY`, `PGM_UNLIKELY`, `PGM_STATIC_ASSERT`, `PGM_GNUC_CACHELINE_ALIGNED`, `PGM_N_ELEMENTS`, `PGM_OFFSETOF`, `PGM_PASTE` and `PGM_GNUC_*` | `ZuLikely`, `ZuUnlikely`, `ZuAssert`, `ZuPP`, `alignas`, standard array extents and `offsetof` | Remove generic compiler and macro wrappers. Use existing Z attributes where appropriate. Use a constant array extent or a span length at the caller. Keep measured prefetch and CPU-specific checksum dispatch only where the shared facilities provide no equivalent. |
| `pgm_assert`, `pgm_assert_cmpint`, `pgm_assert_cmpuint`, `pgm_assert_not_reached`, `pgm_return_*` and `PGM_DISABLE_ASSERT` | `ZuAssert` for compile-time invariants, `ZmAssert` for internal runtime invariants and ordinary status handling at packet/setup boundaries | Keep only checks that protect an actual invariant or bound. Preserve safe handling of invalid input and distinguish an invariant failure from a peer packet rejected on Rx. |
| `pgm_parse`, `pgm_parse_raw`, `pgm_parse_udp_encap`, `get_pgm_options` and `pgm_verify_*` | `ZuBSpan`, `ZuSpan`, `ZuBigEndian` and bounded borrowed views | Replace duplicated pointer/length navigation and field reads. Keep PGM option interpretation, checksum coverage, sequence values and valid-packet handling in the protocol. Retest option chain and uneven checksum offsets. |
| `network_parse`, `parse_interface_entity`, `parse_receive_entity`, `parse_send_entity`, `pgm_strsplit` callers, numeric scans and string folds in `if.c` and `getnetbyname.c` | `ZuTokenizer::Delimited`, `ZuCSpan`, `Zu_nscan`, `ZuCmp` and `ZuICmp` | Parse the existing semicolon, comma and numeric fields from bounded views. Preserve empty/default fields, IPv6 scope and CIDR interpretation. Remove manual generic tokenization when the last consumer moves. Zf owns the outer settings format. |
| `pgm_gsi_create_from_string`, `pgm_gsi_print`, `pgm_gsi_print_r`, `pgm_tsi_print`, `pgm_tsi_print_r` and the formatting paths in `packet_test.c` | `ZuBoxed`, `ZuFmt`, `ZuPrint` and `Zu_nscan` | Parse and print typed decimal octets and port fields while preserving the existing text at its external boundary. Remove the shared static result buffers. Leave GSI generation and TSI layout unchanged. |
| `pgm_snprintf_s`, `pgm_sscanf_s`, `pgm_vsnprintf_s`, `pgm_stpcpy` and generic string append/format callers | `ZuPrint`, `ZuFmt`, `Zu_nscan`, `ZuSpan` and `ZuCSpan` | Use typed formatting and scanning and pass a view to the destination. Leave ownership and heap tuning to Zt. Drop dead wrappers as diagnostics and the private C API disappear. |
| `pgm_wcstombs_s` and Windows adapter/hostname name conversion | `ZuUTF` for UTF-to-UTF conversion and `ZtIconv` for a retained non-UTF encoding boundary | Distinguish documented Unicode from locale conversion. Drop platform glue once Zi owns that path. |
| `bool`, `pgm_bool_t`, `TRUE`, `FALSE`, integer construction macros, `PGM_BEGIN_DECLS` and old `winint*.h` helpers | Native C++ builtins, fixed-width integer headers, actual OS declarations and Z type utilities | Remove fallback declarations for obsolete compilers. Keep actual platform ABI and field widths. |
| `pgm_uint32_*`, `pgm_uint64_*`, `pgm_fp8*`, `pgm_fp16*`, `pgm_csum_block_add`, `pgm_csum_fold` and `pgm_gf*` | Preserve PGM operations. Adopt Zu intrinsics, typed views or endian operations only within them where the semantics match. | The serial number order crosses wrap, the congestion math has binary scaling with set truncation, and the checksum uses one's-complement carry. Ordinary comparison, floating point, decimal fixed point and hashes have different semantics. Keep the FEC and checksum computation unchanged. |

## 6. Adopt Zm

### Intrusive containers

Use one owned node per PGM object. Additional memberships use the
framework's stacked intrusive node forms. Use a shadow node for each
non-owning link. Charge allocation to the outer object and give inner
intrusions an empty heap ID where the framework's shadow policy has not
already done so. Use typed accessors and container removal by node. Keep any required setup lock until stage 8 transfers the
state fully to its shard.

| Pinned OpenPGM symbols and fields | Z facility | Migration and invariant |
| --- | --- | --- |
| `pgm_hashtable_t`, `pgm_hashnode_t` and `pgm_hashtable_{new,insert,lookup,lookup_extended,remove,remove_all,destroy,unref,resize,lookup_node}`; `pgm_sock_t::peers_hashtable`; `recv.c::on_upstream` and `on_downstream` lookup sites | Intrusive `ZmLHash` per receiving Hub, keyed by the full TSI using the stage 5 key policy | Store the hash link in the peer. Preserve the original protected insertion and deletion and transfer it to Rx ownership at stage 8. Preserve the same-peer shortcut through a validated owner-local key or pointer and clear it on unlink. Delete separately allocated `pgm_hashnode_t` cells and the prime growth table. `ZmHash` remains the existing Hub session index. An Rx-owned peer index needs the uncontended `ZmLHash` path and shares no key table with application sessions. |
| `pgm_sock_t::peers_list` and `pgm_peer_t::peers_link`, used by `pgm_new_peer`, `pgm_check_peer_state`, `pgm_min_receiver_expiry` and `pgm_close` | A shadow `ZmList` membership in the same peer node | Preserve iteration order and unlink by node. The peer hash owns the peer. Remove active timer and pending links before releasing the hash's owner reference. Clear the cached last-peer identity on expiry and close. |
| `pgm_sock_t::peers_pending` and `pgm_peer_t::pending_link`, used by `pgm_peer_set_pending`, `pgm_peer_has_pending` and `pgm_flush_peers_pending` | A second shadow `ZmList` membership | Keep existing prepend and consume order and one membership per pending peer. Keep a peer pending if the delivery budget ends before its committed messages drain. Remove it deterministically when empty or cancelled. |
| `pgm_rxw_t::ack_backoff_queue` and `pgm_peer_t::ack_link`, used by `_pgm_add_ack`, `_pgm_remove_ack`, `ack_rb_state` and `next_ack_rb_expiry` | Dedicated shadow `ZmList` membership for ACK state | Preserve queue order and one ACK expiry per peer. Never reuse the peer iteration or pending node for ACK work. Arm its owner timer from the current deadline. |
| `pgm_rxw_t::{nak_backoff_queue,wait_ncf_queue,wait_data_queue}`, `pgm_rxw_state`, `_pgm_rxw_unlink`, `nak_rb_state`, `nak_rpt_state`, `nak_rdata_state` and `next_nak_*_expiry` | Three Rx-owner `ZmList` queues using one mutually exclusive intrusive repair link in a receive slot | Map old push-head/peek-tail to equivalent enqueue and oldest access. Unlink from the old state, update the expiry and counters, then link into the new state. A missing sequence has a state node even without packet bytes. Preserve equal-deadline order and parity grouping. Release links before slot reuse. |
| `pgm_txw_t::retransmit_queue`, `pgm_txw_retransmit_push` and its parity/selective variants, `pgm_txw_retransmit_try_peek`, `pgm_txw_retransmit_remove_head` and `pgm_txw_remove_tail` | Tx-owner shadow `ZmList` indexed by the existing window entry | Enqueue the existing entry once. Preserve request coalescing and the oldest eligible request. Temporary refusal retains the same entry at the head. Eviction removes queued repair before releasing backing. Window ownership provides the reference while a list entry is linked. |
| `pgm_list_*`, `pgm_slist_*` and `pgm_queue_*` in `if.c`, `socket.c` and window callers | Typed intrusive `ZmList` for remaining linked records. Bounded ordered arrays for setup-only group lists after stage 7 | Replace untyped lookup, length, prepend, append, removal and iteration as their callers move. Use non-owning links for same-record memberships. Remove `_pgm_list_remove_link`, old list/queue types and node allocators once the final callers move. |
| `pgm_sock_list`, `pgm_sock_list_lock`, and the adapter's live-instance list | Retain the adapter's Hub lifecycle-owned registry while it enforces uniqueness of the configured shard pair. Use `ZmList` and the existing `ZmLock` for that setup-only registry. | Remove the separate socket admin list and matching process init/refcount once unused. Keep per-Hub nodes and their cleanup independent of packet I/O. |

**ZmPQueue disposition.** [ZmPQueue](../../../zm/src/ZmPQueue.hh) indexes
item ranges by sequence. Its head advances through contiguous items.
The Hub already uses it for application sequence in
[`RxQueue`](../../../zmq/src/ZmqRx.hh). Keep that use. The Rx window
needs direct lookup of an arbitrary sequence, placeholders for missing
packets, parity lookup, and retention after delivery. Its slot array
continues to store that state. The Tx window also retains entries by
sequence after local acceptance. Neither window receives a second
`ZmPQueue` index.

The repair queues are state and deadline queues. `nak_rb_state` also
collects eligible packets by transmission group before submitting a
NAK. Preserve that ordering and grouping with the intrusive lists.
At stage 8 use the existing `ZmScheduler::Timer` machinery for each
owner's earliest required wake, using the protocol's current expiry
calculation. The scheduler already indexes absolute deadlines. No
`ZmPQueue` is needed for this migration. If a later measurement shows
deadline selection masking an eligible expiry, isolate that case and
evaluate an intrusive `ZmRBTree` keyed by absolute deadline and stable
arrival order. That would change expiry ordering and belongs in its own
verified change.

### Other Zm facilities

| Pinned OpenPGM symbols and callers | Z facility | Migration and invariant |
| --- | --- | --- |
| `_pgm_peer_ref`, `pgm_peer_unref`, `pgm_peer_t::ref_count` and the temporary packet reference operations | `ZuObject`/`ZuRef` for strictly shard-local peer or slot state, `ZmObject`/`ZmRef` for shared references | A packet accessible to Hub subscribers is shared. Release the temporary SKB lifetime when Zi owns its backing at stage 8. Peer membership release must precede object destruction. |
| `pgm_malloc*`, `pgm_new`, `pgm_new0`, `pgm_realloc`, `pgm_free`, `pgm_memdup`, `pgm_mem_init` and `pgm_mem_shutdown` | `ZmHeap` for concrete owners, `ZmVHeap` for variable storage before the Zt/Zi conversions | Assign named heaps to the socket, peers, window metadata and setup records. Use value construction and named allocation policies instead of generic exception-unsafe callers. Use the framework's allocation failure policy. Delete heap telemetry duplication. |
| `pgm_alloca` and `pgm_newa` in `source.c` control sends, `receiver.c` control sends, `rxw.c` and `txw.c` parity work, `reed_solomon.c` temporary arrays, `if.c` and `socket.c` | `ZmScratch` for pivots, option/offset/vector arrays and variable-sized workspace. `ZmLocal` for a single large scoped object. Plain value initialization for fixed group requests. | Preserve initialization, alignment and the existing bounds. A packet that may survive the current call uses a Zi pool after stage 8. Keep persistent FEC tables off scratch. |
| `pgm_atomic_{read,write,inc,dec,add,exchange_and_add}32`, `pgm_atomic_*` in `ticket.h` and `pgm_txw_{lead,trail}_atomic` | `ZmAtomic` for genuinely shared values | Map ordered/relaxed access and compare/exchange return semantics explicitly. Use plain owner-local values once stage 8 removes shared protocol mutations. |
| `pgm_mutex_*`, `pgm_rwlock_*`, `pgm_spinlock_*`, `pgm_rwspinlock_*`, `pgm_ticket_*`, `pgm_cond_*`, `pgm_thread_yield`, `pgm_thread_init` and `pgm_thread_shutdown` | `ZmPLock` or `ZmLock` for setup locks, `ZmRWLock` for any remaining shared read/write boundary, `ZmSpinLock` for the existing short atomic region if still needed, `ZmGuard`, `ZmCondition` and `Zm::yield` | Map the lock scope, try-lock polarity, reader/writer semantics and wait predicate. Delete obsolete Windows and legacy compiler implementations. Replace I/O signal/wait with owner posts and the Zi provider at stage 8. |
| `pgm_init`, `pgm_shutdown`, `pgm_*_ref_count` and shared lazy initialization | Initialize immutable state once using existing Hub setup or `ZmSingleton` only where a process-wide object remains needed. Use the existing workload `ZmScheduler` for everything thread-affined. | Delete process counts when the subsystem is gone. No new worker threads or independent timer source. Keep startup failure cleanup deterministic. |
| `pgm_rand_t`, `pgm_rand_create`, `pgm_rand_init`, `pgm_rand_shutdown`, `pgm_rand_int`, `pgm_rand_int_range`, `pgm_random_int` and `pgm_random_int_range` | Owner-local `ZmRandom` | Use the bounded generator with an inclusive upper parameter of `end - begin - 1` for the existing half-open interval. Keep the transport's jitter bounds and caller-approved identity behavior. Keep reproducible seeds in tests. |
| `pgm_time_t`, `pgm_time_update_now`, `pgm_time_init`, `pgm_time_shutdown`, `pgm_*_update` (clock/HPET/TSC/RTC/Windows backends), time conversion macros, and `pgm_time_{before,after}*` | `ZuTime` and `Zm::monotonicNS()` for elapsed/rate bookkeeping, `Zm::now` for the scheduler's absolute timer clock | Replace private clock probing and selection. Keep elapsed calculations in one monotonic domain. Convert a remaining interval to an absolute scheduler deadline using that scheduler's clock. Do not reinterpret a monotonic timestamp as wall time. |
| `pgm_rate_t`, `pgm_rate_create`, `pgm_rate_check`, `pgm_rate_check2`, `pgm_rate_remaining`, `pgm_rate_remaining2` and `pgm_rate_destroy` | Typed Tx-owned state, shared time facilities and `ZmScheduler::Timer` at the provider boundary | Preserve original and repair budgets, byte accounting and arithmetic. Remove sleeps and unnecessary locks. Retain the packet and schedule its earliest permitted retry. None of the generic Zm queues implements this rate policy. |
| `pgm_get_nprocs` and compiler/OS-specific helpers | Workload scheduler parameters and the existing Z topology support where actual host topology is required | A PGM Hub uses its existing workload shards. Delete startup decisions that depended on a second CPU count. Keep checksum feature detection separate from worker topology. |

## 7. Adopt Zt

| Pinned OpenPGM symbols and fields | Z facility | Migration and invariant |
| --- | --- | --- |
| `PGM_PKT_STATE_*`, `PGM_RXW_*` result enum, `pgm_pkt_state_string` and `pgm_rxw_returns_string` | `ZtEnumNS` and generated enum name lookup | Retain values and recovery transitions. Drop manual state-name switches. Keep receive-window tuning options distinct from the Rx result enum. |
| `pgm_type_e`, `PGM_OPT_*`, `PGM_OPT_PRESENT`, `PGM_OPT_END`, `pgm_type_string` and retained counter, option, I/O status and diagnostics enums | `ZtEnumNS` for named values, `ZtFlagsNS` for independent masks | Pin literal wire values and mask bits. Keep encoded option flags separate from option IDs. Status/option enums belonging to deleted socket APIs disappear with their callers at stages 8–9. Keep any named internal PGM outcomes distinct from `Zi::OK` and `Zmq::Outcome`. |
| `pgm_string_t` and `pgm_string_{new,sized_new,append,append_c,append_len,append_printf,append_vprintf,insert_c,insert_len,maybe_expand,printf,truncate,free}`; `pgm_strdup`, `pgm_strconcat`, `pgm_strdup_vprintf`, `pgm_printf_string_upper_bound` and `pgm_vasprintf` | `ZtString` with an explicit PGM heap ID, using view append, splice and typed formatting | Store owned setup and diagnostic text by value. Let small temporaries use builtin capacity, and preserve termination at OS boundaries only. Remove the private grow/format/free routines after their last use. |
| `pgm_strsplit`, `pgm_strfreev`, `pgm_addrinfo_t::{ai_send_addrs,ai_recv_addrs}`, auto-grown interface vectors and `pgm_sock_t::spm_heartbeat_interval` | `ZuTokenizer` and `ZuCSpan` for reading, `ZtArray` or `ZtBuiltin` for values that survive parsing | Preserve token order and the PGM backend's one-group selection. Replace combined tail blocks and sentinel string vectors with typed counts. Preserve heartbeat schedule ordering and let length replace the zero sentinel. Identify the heap of persistent arrays. |
| `pgm_rxw_t::pdata`, `pgm_txw_t::pdata`, `_pgm_rxw_peek`, `_pgm_txw_peek`, `pgm_rxw_create`, `pgm_rxw_destroy`, `pgm_txw_create` and `pgm_txw_shutdown` | Fixed-capacity `ZtArray` storage indexed by the existing sequence-to-slot rule | Allocate to the configured window size at startup, before any intrusive slot link is live. Keep a slot's exact sequence or generation to distinguish modulo collisions. Preserve existing lead/trail and commit frontiers, wrap and expiry. `ZtWindow` and `ZtBitWindow` were checked. Their auto-advance and integer offset contract would change PGM eviction or wrap behavior. Replace storage while keeping PGM control of window advancement. |
| `pgm_rxw_state_t` and `pgm_txw_state_t` overlaid on `pgm_sk_buff_t::cb`, `pgm_rxw_t::bitmap`, `pgm_sock_t::ack_bitmap` and `pgm_sqn_list_t` | Typed Zt slot records and bounded arrays, `ZuBitmap` only for fixed flags whose order and bit positions are unchanged | Keep packet-specific retry counts, checksum cache and retransmit membership on the transport slot. The 32-bit ACK wire masks remain fixed integers with their current shift and sequence convention. `ZtBitmap` owns dynamic bit sets, so it adds storage for these fixed wire fields. Keep selective NAK collection bounded at the existing wire limit. |
| `pgm_rs_t::{GM,RM}`, temporary matrix arrays in `pgm_rs_create` and parity reconstruction arrays in `_pgm_rxw_reconstruct` and `pgm_txw_retransmit_try_peek` | Heap-identified `ZtArray` for persistent tables. `ZtScratch` when a Zt array or string operation is needed on temporary workspace. | Keep dimensions, alignment, algorithm and matrix data intact. Scope borrowed buffers strictly to the computation. Keep the stage 6 `ZmScratch` cases that only require a typed temporary array. |
| Large diagnostic char arrays in `if.c`, `socket.c`, `packet_test.c` and `rxw.c`, and `pgm_wcstombs_s` survivors | `ZtString`/`ZtBuiltin` for formatting storage. `ZtHexDump` for an existing equivalent byte dump, `ZtIconv` for a retained OS encoding conversion. | Stream typed network/field diagnostics. Keep explicit protocol decoding. Remove unused diagnostic renderers only once equivalent logging or the removal of their API establishes that no caller needs them. |

## 8. Adopt Ze, Zf and Zi

| Pinned OpenPGM symbols and callers | Z facility | Migration and invariant |
| --- | --- | --- |
| `pgm_error_t`, `pgm_set_error`, `pgm_error_new_valist`, `pgm_prefix_error`, `pgm_error_add_prefix`, `pgm_propagate_error`, `pgm_clear_error` and `pgm_error_free` | `ZeError` and `ZeEVENT`/`ZeException` at the owning setup or error callback | Carry the native numeric error as a small value. Format context at the existing event boundary and attach the relevant endpoint identity. No separately allocated printf message or pointer-to-pointer error object on Rx or Tx. Preserve the distinction between a setup failure, transient refusal, local terminal send error and peer gap. |
| `pgm_error_from_{errno,win_errno,wsa_errno,eai_errno,h_errno}`, `pgm_adapter_strerror`, `pgm_win_strerror`, `pgm_wsastrerror` and `pgm_gai_strerror_s` | `ZeError` and `Ze::strerror` with Zi provider statuses | Use the provider's numeric results and platform conversion path. Keep parser, sequence and checksum results as PGM values. Remove process-global error translation shims when the last OS call leaves the port. |
| `pgm_log_func_t`, `pgm_log_set_handler`, `pgm_messages_init`, `pgm_messages_shutdown`, `pgm__log(v)`, `pgm_debug`, `pgm_trace`, `pgm_minor`, `pgm_info`, `pgm_warn`, `pgm_error`, `pgm_fatal` and `log_level_text` | `ZiLOG` with Ze severity, and typed `ZeEVENT` for errors | Put tracing on the existing Zi log path. Keep severity and meaningful event context. Delete private global handlers, log masks, initialization and shutdown counters. |
| `pgm_histogram_*`, `pgm_sample_set_t`, `pgm_sock_t::cumulative_stats` and `pgm_peer_t::cumulative_stats` | Zi heap/hash tuning and registered pool telemetry for memory, owner-local named PGM metrics for protocol state | Publish the existing useful counters for repair, loss, rate rejection and live ownership. Reuse telemetry that already measures pool and heap activity. PGM-specific histogram bins have no direct Zi replacement. Preserve measurements the backend exposes until their consumer moves. Remove the private HTML histogram output with the old application-facing API. |
| `pgm_setsockopt` and `pgm_getsockopt` setup fields, `network_parse` and `pgm_getaddrinfo` callers, and old `PGM_*` environment consumers in `mem.c`, `messages.c`, `time.c` and `engine.c` | `ZfStruct` and `ZfCf::handler` on the backend settings passed by `HubCf::protocolCf` | Use typed fields and explicit defaults. Keep PGM setup and bounds independent of OS socket option IDs. Apply `ZiCxnOptions` separately for interface and multicast configuration. Keep `fragment`, `window` and `rate` local to PGM. Remove obsolete library-wide environment knobs with their original subsystems. |
| `pgm_sockaddr_{cmp,family,len,storage_len,port,scope_id,is_addr_multicast,is_addr_unspecified,pton,ntop}`, `pgm_inet_{pton,ntop}`, `pgm_getnodeaddr`, `pgm_gethostbyaddr` and the hostname call in `pgm_gsi_create_from_hostname` | `ZiIP`, `ZiSockAddr`, `Zi::hostname` and `ZiResolver` when name resolution is needed | Use Zi addresses for local and remote packet destinations. Preserve socket family, IPv6 scope and local destination. Keep GSI identity construction and PGM wire address conversion separate. Preserve provider-facing hostname lookup where already used. |
| `pgm_getifaddrs`, `pgm_freeifaddrs`, `pgm_if_{nametoindex,indextoname,indextoaddr}`, `pgm_inet{,6}_lnaof`, `pgm_inet{,6}_network`, `pgm_getnetbyname` and `pgm_getprotobyname` | Provider interface selectors and `ZiIP`. `ZiFile` only for a retained file-based input. | Use the selected provider's link identity and address capabilities. Zi has no general interface enumerator covering every legacy query. Keep the minimum supported platform address query at the provider boundary until its last caller moves. Remove the private network/protocol database paths that became unused. Keep CIDR masks and PGM group-selection semantics for settings the Hub exposes. |
| `pgm_sockaddr_{join_group,leave_group,join_source_group,leave_source_group,block_source,unblock_source,msfilter,multicast_if,multicast_hops,multicast_loop,pktinfo,hdrincl,tos,router_alert,nonblocking}` and `pgm_set_nonblocking` | `ZiCxnOptions`, `ZiMReq` where supported, `ZiMultiplex::udp` and the precursor raw endpoint | Move permissions, IP options, membership and close to the selected provider. Verify any PGM-required capability in the [raw-IP precursor](../../zi/036_raw_ip/plan.md). Keep pure PGM port and option decisions above this boundary. Remove unused legacy socket-option entry points when the capability needed by the Hub is in Zi. |
| `pgm_timer_{check,dispatch,expiration,prepare,lock,unlock}`, `pgm_min_receiver_expiry`, `reset_heartbeat_spm`, `reset_spmr_timer`, peer expiry and active repair retry | `ZmScheduler::Timer` on the workload multiplexer, scheduled on the state owner | Preserve PGM timer choices and counter transitions. Arm the earliest live deadline, update it when queue membership changes, cancel on teardown and drain callbacks on Rx and Tx. Retire peer records only after removing pending, hash and timer membership. |
| `pgm_notify_t` and `pgm_notify_{init,send,read,clear,destroy,is_valid,get_socket}`, `wait_for_event`, `pgm_{poll_info,select_info,wsapoll_info,epoll_ctl}` and the adapter's `ZiEventLoop` watches | `ZiMultiplex` provider callbacks and `run`/`invoke` on the existing workload shards | Drop the private wake fds, readiness discovery and extra event loops after transport migration. Keep readiness and device completion in the provider. Deliver protocol work through an owner continuation carrying the original reference and required fixed metadata. |

### Packet buffers and I/O

| Pinned OpenPGM symbols and current adapter path | Z facility | Migration and invariant |
| --- | --- | --- |
| `pgm_sk_buff_t` fields `head/data/tail/end/len`, `users` and `cb`, `pgm_alloc_skb`, `pgm_skb_get`, `pgm_free_skb` and `pgm_skb_copy` | A registered packet `ZiIOBuf` plus `ZmRef<ZiIOBuf>` and typed protocol slot state | Replace the private packet allocator and lifetime with provider-owned backing. Keep packet protocol fields and queue membership in typed slot metadata independent of the bytes and the buffer's shared cursor. One buffer holds one packet. Use the reference plus fixed offset/length snapshots when one packet is retained by multiple consumers. |
| `pgm_skb_{reserve,put,pull,headroom,tailroom,zero_pad,is_valid,over_panic,under_panic}` and `__pgm_skb_pull` | Allocator geometry, `ZiIOBuf::skip`/`length`, `span()`/`cspan()`, bounded views and direct packet framing in headroom | Reserve the transport's link/IP/UDP geometry and PGM header room before allocation. Advance a receive view to its payload without copying or changing a shared descriptor. Initialize actual on-wire padding at construction. Keep verifies at the packet boundary. |
| `recvskb`, `pgm_recvmsgv`, `pgm_recvmsg`, `pgm_recvfrom`, `pgm_recv`, `pgm_msgv_t`, `pgm_sock_t::rx_buffer`, `pgm_rxw_readv` and `PGM::receive`'s current Rx copy | Direct `ZiConnection::recv` with `ZiRxContext` on the `ZiMultiplex` datagram endpoint. Existing Hub `ZiRxStream` for application framing. | Capture native flags, addresses, interface and raw header provenance with the original reference before crossing shards. PGM Rx parses a complete packet and assembles PGM fragments with its window. Pass a single contiguous frame by reference. If a consumer requires a contiguous reassembled message, copy once into its final Hub allocation. Remove the SKB-to-Hub copy path, APDU vector shim and synthetic reset SKB. Report a gap directly with source identity. |
| `send_odata`, `send_odata_copy`, `send_odatav`, `send_apdu`, `send_rdata`, `pgm_sendv`, `pgm_send_skbv`, `pgm_send`, `pgm_iovec` and the adapter's `m_vector`/`m_count` | Typed workload Tx allocator and `ZiConnection::send`/`ZiTxContext` directly on the chosen `ZiMultiplex` provider | Size producer buffers from packet MPS and framing. Build exactly one PGM packet per buffer. Keep a window reference to the finalized packet and submit an independent range/lease to the provider. Use an operation-local cursor and the packet's destination to retry the same head. Never modify shared payload bytes or reuse submitted backing while a device lease remains. Delete old vectors and copy-on-send packetization. |
| `pgm_sendto`, `pgm_sendto_hops` and control sends `send_ack`, `send_nak`, `send_nak_list`, `send_parity_nak`, `send_spmr`, `send_ncf`, `send_ncf_list` and `pgm_send_spm` | Same typed Tx backing and direct `ZiTxContext` datagram path as original packets | PGM selects multicast or unicast destination, IP options and timing. Construct control bytes in final provider storage. Drop the stack packet plus synchronous send pattern. Keep required Router Alert and header length accounting on native PGM. |
| `pgm_socket`, `pgm_bind`, `pgm_bind3`, `pgm_connect`, `pgm_getsockname`, `pgm_close` and the PGM adapter's setup/stop watches | `ZiMultiplex::udp` for encapsulated PGM, Zi precursor `raw` for native PGM, `ZiConnection` owner callbacks for start and stop | Keep the provider chosen by the workload. Source/destination PGM ports remain inside the protocol. Transfer fixed metadata and packet references on a shard post. Disarm reception and cancel timers, drain Rx then Tx, close the endpoints and retire the backend. |

**Repair header ownership.** In the pin, `send_rdata` rewrites the
stored header from ODATA to RDATA, updates the trail and recomputes the
checksum from the cached payload sum. Local Zi acceptance does not
establish write permission on a provider-owned slot. Reuse the backing
only when the provider guarantees retirement of the old submission
and Tx is the only writer. For a provider with outstanding device
ownership and no writable-slot guarantee exposed at the Zi boundary,
preserve the original packet and build RDATA in a separate registered
packet buffer. Copy its payload once for that repair and record the
copy in the verification results. Keep the in-flight RDATA buffer
through retries. Window eviction and close can release the original
owner while the repair still owns its submission. Check this boundary
with a held device completion and a NAK arriving before retirement.
Inspect both transmitted packet headers and checksum values.

**Why direct datagram callbacks.** [ZiRx](../../../zi/src/ZiRx.hh) offers
stream framing and a one-shot chunk transfer. PGM already has a provider
datagram boundary and needs the native per-datagram metadata alongside
its backing. It uses direct `ZiRxContext` delivery and keeps the Hub's
existing `ZiRxStream` for application framing. [ZiTx](../../../zi/src/ZiTx.hh)
supplies a physical FIFO for prepared output and tracks byte progress.
The Hub already owns one bounded publication queue and PGM selects its
active packet, repair work, and per-datagram completion policy. Use
`ZiTxContext` directly so there is one admission queue and no generic
byte-suffix send after an unsuccessful datagram. Keep any provider-internal `ZiTx` implementation below that boundary.
Deliver one packet result to the PGM Tx owner. The Hub counts completed
packets for the active publication and publishes its single completion
when the last packet settles.

**Ownership check.** Before PGM setup allocates anything, register the
workload's Rx and Tx transport allocators. Test that an original packet
retained by Rx remains valid after the callback, after repair completes
and through Hub close. Test that Tx retirement and window eviction can
occur in either order. Check the callback observes exactly one local
outcome per admitted publication. Confirm that close seals admission
and retires every intrusive membership before state is released. Record
the count of live slots, node allocations and payload copies at each
handoff.
