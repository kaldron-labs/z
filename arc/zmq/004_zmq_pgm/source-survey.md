# OpenPGM source survey

The [adoption map](adoption.md) describes the replacements and the
[implementation plan](plan.md#import-inventory-for-stages-24) lists the
pinned source and its production destination. This record gives each
imported file a disposition and lists its individual declarations.
The source path is relative to the OpenPGM 5.3.128 pin's `openpgm/pgm`
directory. Use the upstream names to find the corresponding statements
after the stage 4 rename.

The inventory includes non-local function definitions, prototypes, types,
named constants, macros and globals from the production manifest and
reachable authored headers. Duplicate declarations are folded within
each file. Universal Ctags supplied an index, cross-checked against the
manifest and the inspected algorithm and I/O paths. Conditional C
headers, macro expansions, anonymous members and preprocessing can
require direct source inspection. Membership fields, op-state fields,
language transformations and policies are called out in the adoption
map and stage 3. This source index records the survey boundary. A symbol
listed in a mapped file may retain its protocol semantics even when its
storage, parsing or I/O changes.

## Production source dispositions

| Pinned path | Stage | Change or retained behavior |
| --- | --- | --- |
| `cpu.c` | 5 | Use Zu primitives where equivalent. Retain CPU checks needed by the existing SIMD checksum dispatch. Delete private prefetch wrappers after converting users. |
| `thread.c` | 6, 8 | Use Zm atomics, locks, condition and workload sharding. Remove native thread/bootstrap fallback and locks made obsolete by Zi ownership. |
| `mem.c` | 6–8 | Replace private allocation, scratch and growth wrappers with named Zm, Zt and Zi allocation. Remove debug flags with the replaced allocator. |
| `string.c` | 5–8 | Use Zu parsing/views and Zt owned strings. Remove formatting wrappers when all diagnostic and parsing callers move. |
| `list.c` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `slist.c` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `queue.c` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `hashtable.c` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `messages.c` | 5, 7, 8 | Convert assertions and typed names. Use ZiLog and Ze events, shared tuning telemetry and owner-local protocol metrics. Remove dead standalone renderers and global control. |
| `error.c` | 7, 8 | Use typed status and ZeError/ZeEVENT at native and setup boundaries. Keep internal PGM result meanings. |
| `math.c` | 5–7 | Use Zu for binary shifts and size arithmetic. Zm and Zt replace prime-table and custom growth policies. |
| `packet_parse.c` | 5, 7, 8 | Use bounded views and enum names. Move IP/UDP framing metadata to Zi and keep PGM option/checksum parsing. |
| `packet_test.c` | 5, 7, 8–9 | Use typed print/enum/address diagnostics for live callers. Retire diagnostics specific to the old standalone API. |
| `sockaddr.c` | 5, 8 | Move generic native address/options to Zi and keep PGM wire NLA conversion. Use provider capabilities for membership and IP headers. |
| `time.c` | 5, 6, 8 | Use Zu/Zm time values and existing clocks for clock sources and units. Transfer scheduled callbacks to the owner on Zi. |
| `if.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `inet_lnaof.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `getifaddrs.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `get_nprocs.c` | 6, 8 | Use Zm atomics, locks, condition and workload sharding. Remove native thread/bootstrap fallback and locks made obsolete by Zi ownership. |
| `getnetbyname.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `getnodeaddr.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `getprotobyname.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `indextoaddr.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `indextoname.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `nametoindex.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `inet_network.c` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `md5.c` | 3–4 | Preserve the pinned GSI input-processing dependency and output. The surveyed Z layers supply no interchangeable facility for that identity behavior. |
| `rand.c` | 6 | Use owner-local ZmRandom with the original half-open bounds at the call sites. |
| `gsi.c` | 5, 6, 8 | Keep exact identities and wire fields. Use Zu comparison/hash/printing, the typed Zm peer key and Zi hostname/address facilities. |
| `tsi.c` | 5, 6, 8 | Keep exact identities and wire fields. Use Zu comparison/hash/printing, the typed Zm peer key and Zi hostname/address facilities. |
| `txw.c` | 5–8 | Retain serial-number order, window and repair semantics. Migrate ownership and intrusive links, slot storage and packet references. |
| `rxw.c` | 5–8 | Retain serial-number order, window and repair semantics. Migrate ownership and intrusive links, slot storage and packet references. |
| `skbuff.c` | 5, 6, 8–9 | Use bounded spans and explicit ownership. Replace packet backing and APDU/vectors with Zi buffers and retire the old wrappers. |
| `socket.c` | 5–9 | Move internal ownership, typed fields and I/O to Z. Delete application socket API after the final internal caller and keep backend entry points. |
| `source.c` | 5–8 | Keep PGM construction and scheduling decisions. Move mask operations, distinct intrusive state, scratch, backing and send progress to the matching Z facilities. |
| `receiver.c` | 5–8 | Retain Rx recovery policy, move peer indices and deadlines to Zm, state to named Zt types, and all datagrams and callback dispatch to Zi. |
| `recv.c` | 5, 6, 8–9 | Keep PGM event dispatch. Move peer lookup to the typed hash, move raw/UDP Rx and ancillary handling to Zi, and retire synchronous application receive wrappers. |
| `engine.c` | 6, 8, 9 | Share immutable initialization only where needed. Replace process refcounts, privilege/socket bootstrap and admin surfaces with workload and provider lifetime. |
| `timer.c` | 6, 8 | Preserve PGM deadline policy. Use Zm clocks and the workload scheduler timer to replace private polling and readiness calculations. |
| `net.c` | 8 | Replace wake fds, private nonblocking behavior and sendto wrappers with owner callbacks and the Zi datagram provider. |
| `rate_control.c` | 6, 8 | Retain rate accounting in typed Tx-owned state. Reuse clock and scheduler facilities for availability and retry. |
| `checksum.c` | 5, 8 | Keep the internet checksum, odd-offset folding and complete coverage. Replace generic span/endian reads, then remove checksum-and-copy paths whose only purpose was repacketizing a payload. |
| `reed_solomon.c` | 6, 7 | Move work arrays to named Zm/Zt storage. Keep the existing FEC computation and matrix values. |
| `galois_tables.c` | 5, 7 | Keep the protocol field operations and pinned table. Zt only owns replaceable scratch and storage. |
| `wsastrerror.c` | 7, 8 | Use typed status and ZeError/ZeEVENT at native and setup boundaries. Keep internal PGM result meanings. |
| `histogram.c` | 5, 7, 8 | Convert assertions and typed names. Use ZiLog and Ze events, shared tuning telemetry and owner-local protocol metrics. Remove dead standalone renderers and global control. |
| `version_generator.py → version.c` | 3–5, 9 | Use private C++ headers and configured types. Preserve the pinned version values and provenance. Delete the public umbrella headers when no consumers remain. |
| `include/impl/byteorder.h` | 5 | Replace language, endian and compiler duplication with Zu and the configured C++ toolchain. Remove obsolete platform shims and preserve wire representation. |
| `include/impl/checksum.h` | 5, 8 | Keep the internet checksum, odd-offset folding and complete coverage. Replace generic span/endian reads, then remove checksum-and-copy paths whose only purpose was repacketizing a payload. |
| `include/impl/cpu.h` | 5 | Use Zu primitives where equivalent. Retain CPU checks needed by the existing SIMD checksum dispatch. Delete private prefetch wrappers after converting users. |
| `include/impl/endian.h` | 5 | Replace language, endian and compiler duplication with Zu and the configured C++ toolchain. Remove obsolete platform shims and preserve wire representation. |
| `include/impl/engine.h` | 6, 8, 9 | Share immutable initialization only where needed. Replace process refcounts, privilege/socket bootstrap and admin surfaces with workload and provider lifetime. |
| `include/impl/errno.h` | 7, 8 | Use typed status and ZeError/ZeEVENT at native and setup boundaries. Keep internal PGM result meanings. |
| `include/impl/fixed.h` | 5 | Preserve PGM binary fixed-point scaling, intermediate width and truncation. No Z decimal or floating-point type has those semantics. |
| `include/impl/framework.h` | 3–5, 9 | Use private C++ headers and configured types. Preserve the pinned version values and provenance. Delete the public umbrella headers when no consumers remain. |
| `include/impl/galois.h` | 5, 7 | Keep the protocol field operations and pinned table. Zt only owns replaceable scratch and storage. |
| `include/impl/get_nprocs.h` | 6, 8 | Use Zm atomics, locks, condition and workload sharding. Remove native thread/bootstrap fallback and locks made obsolete by Zi ownership. |
| `include/impl/getifaddrs.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/getnetbyname.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/getnodeaddr.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/getprotobyname.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/hashtable.h` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `include/impl/histogram.h` | 5, 7, 8 | Convert assertions and typed names. Use ZiLog and Ze events, shared tuning telemetry and owner-local protocol metrics. Remove dead standalone renderers and global control. |
| `include/impl/i18n.h` | 5, 7, 8 | Convert assertions and typed names. Use ZiLog and Ze events, shared tuning telemetry and owner-local protocol metrics. Remove dead standalone renderers and global control. |
| `include/impl/indextoaddr.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/indextoname.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/inet_lnaof.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/inet_network.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/ip.h` | 5, 8 | Move generic native address/options to Zi and keep PGM wire NLA conversion. Use provider capabilities for membership and IP headers. |
| `include/impl/list.h` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `include/impl/math.h` | 5–7 | Use Zu for binary shifts and size arithmetic. Zm and Zt replace prime-table and custom growth policies. |
| `include/impl/md5.h` | 3–4 | Preserve the pinned GSI input-processing dependency and output. The surveyed Z layers supply no interchangeable facility for that identity behavior. |
| `include/impl/mem.h` | 6–8 | Replace private allocation, scratch and growth wrappers with named Zm, Zt and Zi allocation. Remove debug flags with the replaced allocator. |
| `include/impl/messages.h` | 5, 7, 8 | Convert assertions and typed names. Use ZiLog and Ze events, shared tuning telemetry and owner-local protocol metrics. Remove dead standalone renderers and global control. |
| `include/impl/nametoindex.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/impl/net.h` | 8 | Replace wake fds, private nonblocking behavior and sendto wrappers with owner callbacks and the Zi datagram provider. |
| `include/impl/notify.h` | 8 | Replace wake fds, private nonblocking behavior and sendto wrappers with owner callbacks and the Zi datagram provider. |
| `include/impl/packet_parse.h` | 5, 7, 8 | Use bounded views and enum names. Move IP/UDP framing metadata to Zi and keep PGM option/checksum parsing. |
| `include/impl/packet_test.h` | 5, 7, 8–9 | Use typed print/enum/address diagnostics for live callers. Retire diagnostics specific to the old standalone API. |
| `include/impl/processor.h` | 5 | Use Zu primitives where equivalent. Retain CPU checks needed by the existing SIMD checksum dispatch. Delete private prefetch wrappers after converting users. |
| `include/impl/queue.h` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `include/impl/rand.h` | 6 | Use owner-local ZmRandom with the original half-open bounds at the call sites. |
| `include/impl/rate_control.h` | 6, 8 | Retain rate accounting in typed Tx-owned state. Reuse clock and scheduler facilities for availability and retry. |
| `include/impl/receiver.h` | 5–8 | Retain Rx recovery policy, move peer indices and deadlines to Zm, state to named Zt types, and all datagrams and callback dispatch to Zi. |
| `include/impl/reed_solomon.h` | 6, 7 | Move work arrays to named Zm/Zt storage. Keep the existing FEC computation and matrix values. |
| `include/impl/rwspinlock.h` | 6, 8 | Use Zm atomics, locks, condition and workload sharding. Remove native thread/bootstrap fallback and locks made obsolete by Zi ownership. |
| `include/impl/rxw.h` | 5–8 | Retain serial-number order, window and repair semantics. Migrate ownership and intrusive links, slot storage and packet references. |
| `include/impl/security.h` | 5–8 | Move formatting, scanning, bounded strings, coding conversion and OS error handling to Zu/Zt/Ze and provider input. Remove environment and file wrappers when their consumers move. |
| `include/impl/slist.h` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `include/impl/sn.h` | 5 | Keep modular serial ordering. Use explicit fixed-width unsigned representation with existing packet sequence semantics. |
| `include/impl/sockaddr.h` | 5, 8 | Move generic native address/options to Zi and keep PGM wire NLA conversion. Use provider capabilities for membership and IP headers. |
| `include/impl/socket.h` | 5–9 | Move internal ownership, typed fields and I/O to Z. Delete application socket API after the final internal caller and keep backend entry points. |
| `include/impl/source.h` | 5–8 | Keep PGM construction and scheduling decisions. Move mask operations, distinct intrusive state, scratch, backing and send progress to the matching Z facilities. |
| `include/impl/sqn_list.h` | 7 | Use a bounded typed array and count. Preserve wire count bounds and NAK ordering. |
| `include/impl/string.h` | 5–8 | Use Zu parsing/views and Zt owned strings. Remove formatting wrappers when all diagnostic and parsing callers move. |
| `include/impl/thread.h` | 6, 8 | Use Zm atomics, locks, condition and workload sharding. Remove native thread/bootstrap fallback and locks made obsolete by Zi ownership. |
| `include/impl/ticket.h` | 6, 8 | Use Zm atomics, locks, condition and workload sharding. Remove native thread/bootstrap fallback and locks made obsolete by Zi ownership. |
| `include/impl/time.h` | 5, 6, 8 | Use Zu/Zm time values and existing clocks for clock sources and units. Transfer scheduled callbacks to the owner on Zi. |
| `include/impl/timer.h` | 6, 8 | Preserve PGM deadline policy. Use Zm clocks and the workload scheduler timer to replace private polling and readiness calculations. |
| `include/impl/tsi.h` | 5, 6, 8 | Keep exact identities and wire fields. Use Zu comparison/hash/printing, the typed Zm peer key and Zi hostname/address facilities. |
| `include/impl/txw.h` | 5–8 | Retain serial-number order, window and repair semantics. Migrate ownership and intrusive links, slot storage and packet references. |
| `include/impl/wsastrerror.h` | 7, 8 | Use typed status and ZeError/ZeEVENT at native and setup boundaries. Keep internal PGM result meanings. |
| `include/pgm/atomic.h` | 6, 8 | Use Zm atomics, locks, condition and workload sharding. Remove native thread/bootstrap fallback and locks made obsolete by Zi ownership. |
| `include/pgm/engine.h` | 6, 8, 9 | Share immutable initialization only where needed. Replace process refcounts, privilege/socket bootstrap and admin surfaces with workload and provider lifetime. |
| `include/pgm/error.h` | 7, 8 | Use typed status and ZeError/ZeEVENT at native and setup boundaries. Keep internal PGM result meanings. |
| `include/pgm/gsi.h` | 5, 6, 8 | Keep exact identities and wire fields. Use Zu comparison/hash/printing, the typed Zm peer key and Zi hostname/address facilities. |
| `include/pgm/if.h` | 5–8 | Use Zu token parsing, Zm links, Zt owned setup values and Zi interface/address facilities. Keep needed group/route policy and provider-specific queries. |
| `include/pgm/in.h` | 5, 8 | Move generic native address/options to Zi and keep PGM wire NLA conversion. Use provider capabilities for membership and IP headers. |
| `include/pgm/list.h` | 5–7 | Use typed keys and named intrusive Zm memberships. Move cold setup value arrays to Zt. Remove generic record allocation and all original container APIs. |
| `include/pgm/macros.h` | 5 | Replace language, endian and compiler duplication with Zu and the configured C++ toolchain. Remove obsolete platform shims and preserve wire representation. |
| `include/pgm/mem.h` | 6–8 | Replace private allocation, scratch and growth wrappers with named Zm, Zt and Zi allocation. Remove debug flags with the replaced allocator. |
| `include/pgm/messages.h` | 5, 7, 8 | Convert assertions and typed names. Use ZiLog and Ze events, shared tuning telemetry and owner-local protocol metrics. Remove dead standalone renderers and global control. |
| `include/pgm/msgv.h` | 5, 6, 8–9 | Use bounded spans and explicit ownership. Replace packet backing and APDU/vectors with Zi buffers and retire the old wrappers. |
| `include/pgm/packet.h` | 5, 7 | Use endian wire fields and named values. Retain PGM packet/option IDs, fixed wire layout and protocol-specific field meanings. |
| `include/pgm/pgm.h` | 3–5, 9 | Use private C++ headers and configured types. Preserve the pinned version values and provenance. Delete the public umbrella headers when no consumers remain. |
| `include/pgm/skbuff.h` | 5, 6, 8–9 | Use bounded spans and explicit ownership. Replace packet backing and APDU/vectors with Zi buffers and retire the old wrappers. |
| `include/pgm/socket.h` | 5–9 | Move internal ownership, typed fields and I/O to Z. Delete application socket API after the final internal caller and keep backend entry points. |
| `include/pgm/time.h` | 5, 6, 8 | Use Zu/Zm time values and existing clocks for clock sources and units. Transfer scheduled callbacks to the owner on Zi. |
| `include/pgm/tsi.h` | 5, 6, 8 | Keep exact identities and wire fields. Use Zu comparison/hash/printing, the typed Zm peer key and Zi hostname/address facilities. |
| `include/pgm/types.h` | 5 | Replace language, endian and compiler duplication with Zu and the configured C++ toolchain. Remove obsolete platform shims and preserve wire representation. |
| `include/pgm/version.h` | 3–5, 9 | Use private C++ headers and configured types. Preserve the pinned version values and provenance. Delete the public umbrella headers when no consumers remain. |
| `include/pgm/winint.h` | 5 | Replace language, endian and compiler duplication with Zu and the configured C++ toolchain. Remove obsolete platform shims and preserve wire representation. |
| `include/pgm/wininttypes.h` | 5 | Replace language, endian and compiler duplication with Zu and the configured C++ toolchain. Remove obsolete platform shims and preserve wire representation. |
| `include/pgm/zinttypes.h` | 5 | Replace language, endian and compiler duplication with Zu and the configured C++ toolchain. Remove obsolete platform shims and preserve wire representation. |

## Symbol index

### `cpu.c`

- **Functions.** `__cpuidex`, `_xgetbv`, `pgm_cpuid`

### `thread.c`

- **Functions.** `_pgm_rwlock_signal`, `pgm_cond_broadcast`, `pgm_cond_free`, `pgm_cond_init`,
  `pgm_cond_signal`, `pgm_cond_wait`, `pgm_mutex_free`, `pgm_mutex_init`, `pgm_rwlock_free`,
  `pgm_rwlock_init`, `pgm_rwlock_reader_lock`, `pgm_rwlock_reader_trylock`,
  `pgm_rwlock_reader_unlock`, `pgm_rwlock_writer_lock`, `pgm_rwlock_writer_trylock`,
  `pgm_rwlock_writer_unlock`, `pgm_spinlock_free`, `pgm_spinlock_init`, `pgm_thread_init`,
  `pgm_thread_shutdown`
- **Macros, values and globals.** `PGM_GNUC_READ_MOSTLY`, `cond_event_tls`, `posix_check_cmd`,
  `posix_check_err`, `thread_ref_count`, `win32_check_cmd`, `win32_check_err`

### `mem.c`

- **Functions.** `debug_key_matches`, `pgm_free`, `pgm_malloc`, `pgm_malloc0`, `pgm_malloc0_n`,
  `pgm_malloc_n`, `pgm_mem_init`, `pgm_mem_shutdown`, `pgm_memdup`, `pgm_parse_debug_string`,
  `pgm_realloc`
- **Types.** `pgm_debug_key_t`
- **Macros, values and globals.** `PGM_GNUC_READ_MOSTLY`, `SIZE_OVERFLOWS`, `mem_ref_count`,
  `strcasecmp`

### `string.c`

- **Functions.** `pgm_printf_string_upper_bound`, `pgm_stpcpy`, `pgm_strconcat`, `pgm_strdup`,
  `pgm_strdup_vprintf`, `pgm_strfreev`, `pgm_string_append`, `pgm_string_append_c`,
  `pgm_string_append_len`, `pgm_string_append_printf`, `pgm_string_append_vprintf`,
  `pgm_string_free`, `pgm_string_insert_c`, `pgm_string_insert_len`, `pgm_string_maybe_expand`,
  `pgm_string_new`, `pgm_string_printf`, `pgm_string_sized_new`, `pgm_string_truncate`,
  `pgm_strsplit`, `pgm_vasprintf`
- **Macros, values and globals.** `_GNU_SOURCE`

### `list.c`

- **Functions.** `_pgm_list_remove_link`, `pgm_list_append`, `pgm_list_delete_link`,
  `pgm_list_last`, `pgm_list_length`, `pgm_list_prepend_link`, `pgm_list_remove_link`

### `slist.c`

- **Functions.** `pgm_slist_append`, `pgm_slist_free`, `pgm_slist_last`, `pgm_slist_length`,
  `pgm_slist_prepend`, `pgm_slist_prepend_link`, `pgm_slist_remove`, `pgm_slist_remove_first`

### `queue.c`

- **Functions.** `pgm_queue_is_empty`, `pgm_queue_peek_tail_link`, `pgm_queue_pop_tail_link`,
  `pgm_queue_push_head_link`, `pgm_queue_unlink`

### `hashtable.c`

- **Functions.** `pgm_hash_node_destroy`, `pgm_hash_node_new`, `pgm_hash_nodes_destroy`,
  `pgm_hashtable_destroy`, `pgm_hashtable_insert`, `pgm_hashtable_lookup`,
  `pgm_hashtable_lookup_extended`, `pgm_hashtable_lookup_node`, `pgm_hashtable_new`,
  `pgm_hashtable_remove`, `pgm_hashtable_remove_all`, `pgm_hashtable_resize`, `pgm_hashtable_unref`,
  `pgm_int_equal`, `pgm_int_hash`, `pgm_str_equal`, `pgm_str_hash`
- **Types.** `pgm_hashnode_t`, `pgm_hashtable_t`
- **Macros, values and globals.** `HASHTABLE_MAX_SIZE`, `HASHTABLE_MIN_SIZE`, `PGM_HASHTABLE_RESIZE`

### `messages.c`

- **Functions.** `log_level_text`, `pgm__log`, `pgm__logv`, `pgm_log_set_handler`,
  `pgm_messages_init`, `pgm_messages_shutdown`
- **Macros, values and globals.** `PGM_GNUC_READ_MOSTLY`, `log_levels`, `messages_mutex`,
  `messages_ref_count`

### `error.c`

- **Functions.** `pgm_clear_error`, `pgm_error_add_prefix`, `pgm_error_free`,
  `pgm_error_from_eai_errno`, `pgm_error_from_errno`, `pgm_error_from_h_errno`,
  `pgm_error_from_win_errno`, `pgm_error_from_wsa_errno`, `pgm_error_new_valist`,
  `pgm_prefix_error`, `pgm_propagate_error`, `pgm_set_error`
- **Macros, values and globals.** `ERROR_OVERWRITTEN_WARNING`

### `math.c`

- **Functions.** `pgm_spaced_primes_closest`
- **Macros, values and globals.** `primes`

### `packet_parse.c`

- **Functions.** `pgm_parse`, `pgm_parse_raw`, `pgm_parse_udp_encap`, `pgm_verify_ack`,
  `pgm_verify_nak`, `pgm_verify_ncf`, `pgm_verify_nnak`, `pgm_verify_poll`, `pgm_verify_polr`,
  `pgm_verify_spm`, `pgm_verify_spmr`
- **Macros, values and globals.** `PGM_DISABLE_ASSERT`, `PGM_MIN_ACK_SIZE`, `PGM_MIN_NAK_SIZE`,
  `PGM_MIN_POLL_SIZE`, `PGM_MIN_SIZE`, `PGM_MIN_SPM_SIZE`

### `packet_test.c`

- **Functions.** `pgm_gethostbyaddr`, `pgm_ipopt_print`, `pgm_print_ack`, `pgm_print_nak`,
  `pgm_print_ncf`, `pgm_print_nnak`, `pgm_print_odata`, `pgm_print_options`, `pgm_print_packet`,
  `pgm_print_poll`, `pgm_print_polr`, `pgm_print_rdata`, `pgm_print_spm`, `pgm_print_spmr`,
  `pgm_type_string`, `pgm_udpport_string`
- **Macros, values and globals.** `IP_DF`, `IP_MF`, `IP_OFFMASK`, `IP_RDF`, `PGM_MIN_NAK_SIZE`,
  `PGM_MIN_POLL_SIZE`, `PGM_MIN_SPM_SIZE`

### `sockaddr.c`

- **Functions.** `pgm_in6_mask2len`, `pgm_in_len2mask`, `pgm_in_mask2len`, `pgm_inet_ntop`,
  `pgm_inet_pton`, `pgm_nla_to_sockaddr`, `pgm_sockaddr_block_source`, `pgm_sockaddr_cmp`,
  `pgm_sockaddr_family`, `pgm_sockaddr_hdrincl`, `pgm_sockaddr_is_addr_multicast`,
  `pgm_sockaddr_is_addr_unspecified`, `pgm_sockaddr_join_group`, `pgm_sockaddr_join_source_group`,
  `pgm_sockaddr_leave_group`, `pgm_sockaddr_leave_source_group`, `pgm_sockaddr_len`,
  `pgm_sockaddr_msfilter`, `pgm_sockaddr_multicast_hops`, `pgm_sockaddr_multicast_if`,
  `pgm_sockaddr_multicast_loop`, `pgm_sockaddr_nonblocking`, `pgm_sockaddr_ntop`,
  `pgm_sockaddr_pktinfo`, `pgm_sockaddr_port`, `pgm_sockaddr_prefixlen`, `pgm_sockaddr_pton`,
  `pgm_sockaddr_router_alert`, `pgm_sockaddr_scope_id`, `pgm_sockaddr_storage_len`,
  `pgm_sockaddr_to_nla`, `pgm_sockaddr_tos`, `pgm_sockaddr_unblock_source`
- **Macros, values and globals.** `IPV6_ADD_MEMBERSHIP`, `IPV6_DROP_MEMBERSHIP`,
  `IP_MAX_MEMBERSHIPS`, `SOL_IP`, `SOL_IPV6`

### `time.c`

- **Functions.** `hpet_to_ns`, `hpet_to_us`, `ns_to_tsc`, `pgm_clock_update`, `pgm_ftime_update`,
  `pgm_gettimeofday_update`, `pgm_hpet_init`, `pgm_hpet_shutdown`, `pgm_hpet_update`,
  `pgm_mmtime_update`, `pgm_queryperformancecounter_update`, `pgm_rdtsc`, `pgm_rtc_init`,
  `pgm_rtc_shutdown`, `pgm_rtc_update`, `pgm_time_conv`, `pgm_time_conv_from_reset`,
  `pgm_time_init`, `pgm_time_shutdown`, `pgm_tsc_init`, `pgm_tsc_update`, `set_hpet_mul`,
  `set_tsc_mul`, `tsc_to_ns`, `tsc_to_us`, `us_to_tsc`
- **Types.** `hpet_counter_t`
- **Macros, values and globals.** `HPET_COUNTER_CLK_PERIOD`, `HPET_COUNT_SIZE_CAP`,
  `HPET_GENERAL_CAPS_REGISTER`, `HPET_MAIN_COUNTER_REGISTER`, `HPET_MMAP_SIZE`, `HPET_NS_SCALE`,
  `HPET_US_SCALE`, `PGM_GNUC_READ_MOSTLY`, `TSC_NS_SCALE`, `TSC_US_SCALE`, `WIN32_LEAN_AND_MEAN`,
  `fsecs_to_nsecs`, `fsecs_to_usecs`, `hpet_last`, `hpet_offset`, `msecs_to_nsecs`, `msecs_to_secs`,
  `msecs_to_usecs`, `nsecs_to_msecs`, `nsecs_to_secs`, `nsecs_to_usecs`, `rtc_count`,
  `secs_to_msecs`, `secs_to_nsecs`, `secs_to_usecs`, `time_ref_count`, `usecs_to_msecs`,
  `usecs_to_nsecs`, `usecs_to_secs`, `wTimerRes`

### `if.c`

- **Functions.** `bind_gsr_to_interface`, `ifa_flags_to_string`, `interface_req_to_string`,
  `is_in_net`, `is_in_net6`, `is_network_char`, `network_parse`, `parse_group`, `parse_interface`,
  `parse_interface_entity`, `parse_receive_entity`, `parse_send_entity`, `pgm_addrinfo_to_string`,
  `pgm_freeaddrinfo`, `pgm_getaddrinfo`, `pgm_gsr_to_string`, `pgm_if_print_all`,
  `resolve_af_from_entity`, `resolve_af_from_interface`, `resolve_af_from_node`,
  `resolve_gsr_from_entity`, `resolve_interface`, `set_default_multicast_group`
- **Types.** `interface_req`
- **Macros, values and globals.** `ENTITY_ERROR`, `ENTITY_INTERFACE`, `ENTITY_RECEIVE`,
  `ENTITY_SEND`, `IF6_DEFAULT_INIT`, `IF_DEBUG`, `IF_DEFAULT_GROUP`, `IP_MULTICAST`, `IR_STRLEN`,
  `IS_HOSTNAME`, `IS_IP`, `IS_IP6`, `IS_IP6_WITH_ZONE`, `IS_NETPARAM`, `_GNU_SOURCE`,
  `if6_default_group_addr`

### `inet_lnaof.c`

- **Functions.** `pgm_inet6_lnaof`, `pgm_inet_lnaof`

### `getifaddrs.c`

- **Functions.** `_pgm_getadaptersaddresses`, `_pgm_getadaptersinfo`, `_pgm_getifaddrs`,
  `_pgm_getlifaddrs`, `_pgm_heap_alloc`, `_pgm_heap_free`, `pgm_freeifaddrs`, `pgm_getifaddrs`
- **Types.** `_pgm_ifaddrs_t`
- **Macros, values and globals.** `DEFAULT_BUFFER_SIZE`, `IN6_IS_ADDR_TEREDO`, `IN_LINKLOCAL`,
  `MAX_TRIES`

### `get_nprocs.c`

- **Functions.** `_pgm_apple_get_nprocs`, `_pgm_gettid`, `_pgm_pset_get_nprocs`,
  `_pgm_sched_get_nprocs`, `_pgm_sysconf_get_nprocs`, `_pgm_win32_get_nprocs`, `pgm_get_nprocs`
- **Macros, values and globals.** `_GNU_SOURCE`

### `getnetbyname.c`

- **Functions.** `_pgm_compat_endnetent`, `_pgm_compat_getnetbyname`, `_pgm_compat_getnetent`,
  `_pgm_compat_setnetent`, `_pgm_native_getnetbyname`, `pgm_getnetbyname`
- **Macros, values and globals.** `MAXALIASES`, `PATH_NETWORKS`, `line`, `net`, `net_aliases`,
  `netfh`

### `getnodeaddr.c`

- **Functions.** `pgm_freenodeaddr`, `pgm_get_multicast_enabled_node_addr`, `pgm_getnodeaddr`
- **Macros, values and globals.** `IP_MULTICAST`, `_USE_IRS`

### `getprotobyname.c`

- **Functions.** `_pgm_native_getprotobyname`, `pgm_getprotobyname`
- **Macros, values and globals.** `MAXALIASES`, `line`, `proto`, `proto_aliases`

### `indextoaddr.c`

- **Functions.** `pgm_if_indextoaddr`

### `indextoname.c`

- **Functions.** `pgm_if_indextoname`

### `nametoindex.c`

- **Functions.** `_pgm_getadaptersaddresses_nametoindex`, `_pgm_getadaptersinfo_nametoindex`,
  `_pgm_heap_alloc`, `_pgm_heap_free`, `pgm_if_nametoindex`
- **Macros, values and globals.** `DEFAULT_BUFFER_SIZE`, `MAX_TRIES`

### `inet_network.c`

- **Functions.** `cidr_to_netmask`, `pgm_inet6_network`, `pgm_inet_makeaddr`, `pgm_inet_network`,
  `pgm_sa6_network`

### `md5.c`

- **Functions.** `_pgm_md5_process_block`, `_pgm_md5_read_ctx`, `pgm_md5_finish_ctx`,
  `pgm_md5_init_ctx`, `pgm_md5_process_bytes`
- **Macros, values and globals.** `CYCLIC`, `FF`, `FG`, `FH`, `FI`, `OP`, `SWAP`, `UNALIGNED_P`,
  `fillbuf`

### `rand.c`

- **Functions.** `pgm_rand_create`, `pgm_rand_init`, `pgm_rand_int`, `pgm_rand_int_range`,
  `pgm_rand_shutdown`, `pgm_random_int`, `pgm_random_int_range`
- **Macros, values and globals.** `global_rand`, `rand_mutex`, `rand_ref_count`

### `gsi.c`

- **Functions.** `pgm_gsi_create_from_addr`, `pgm_gsi_create_from_data`,
  `pgm_gsi_create_from_hostname`, `pgm_gsi_create_from_string`, `pgm_gsi_equal`, `pgm_gsi_print`,
  `pgm_gsi_print_r`

### `tsi.c`

- **Functions.** `pgm_tsi_equal`, `pgm_tsi_hash`, `pgm_tsi_print`, `pgm_tsi_print_r`

### `txw.c`

- **Functions.** `_pgm_txw_peek`, `pgm_tsi_is_null`, `pgm_txw_add`, `pgm_txw_create`,
  `pgm_txw_get_unfolded_checksum`, `pgm_txw_inc_retransmit_count`, `pgm_txw_peek`,
  `pgm_txw_remove_tail`, `pgm_txw_retransmit_can_peek`, `pgm_txw_retransmit_is_empty`,
  `pgm_txw_retransmit_push`, `pgm_txw_retransmit_push_parity`, `pgm_txw_retransmit_push_selective`,
  `pgm_txw_retransmit_remove_head`, `pgm_txw_retransmit_try_peek`, `pgm_txw_set_unfolded_checksum`,
  `pgm_txw_shutdown`
- **Macros, values and globals.** `PGM_DISABLE_ASSERT`

### `rxw.c`

- **Functions.** `_pgm_rxw_add_placeholder`, `_pgm_rxw_add_placeholder_range`, `_pgm_rxw_append`,
  `_pgm_rxw_commit_is_empty`, `_pgm_rxw_commit_length`, `_pgm_rxw_define`, `_pgm_rxw_find_missing`,
  `_pgm_rxw_has_payload_op`, `_pgm_rxw_incoming_is_empty`, `_pgm_rxw_incoming_length`,
  `_pgm_rxw_incoming_read`, `_pgm_rxw_incoming_read_apdu`, `_pgm_rxw_insert`,
  `_pgm_rxw_is_apdu_complete`, `_pgm_rxw_is_apdu_lost`, `_pgm_rxw_is_first_of_tg_sqn`,
  `_pgm_rxw_is_invalid_payload_op`, `_pgm_rxw_is_invalid_var_pktlen`, `_pgm_rxw_is_last_of_tg_sqn`,
  `_pgm_rxw_is_tg_sqn_lost`, `_pgm_rxw_peek`, `_pgm_rxw_pkt_sqn`, `_pgm_rxw_reconstruct`,
  `_pgm_rxw_recovery_append`, `_pgm_rxw_recovery_update`, `_pgm_rxw_remove_trail`,
  `_pgm_rxw_shuffle_parity`, `_pgm_rxw_state`, `_pgm_rxw_tg_sqn`, `_pgm_rxw_unlink`,
  `_pgm_rxw_update_lead`, `_pgm_rxw_update_trail`, `_pgm_tsi_is_null`, `pgm_pkt_state_string`,
  `pgm_rxw_add`, `pgm_rxw_confirm`, `pgm_rxw_create`, `pgm_rxw_destroy`, `pgm_rxw_dump`,
  `pgm_rxw_lost`, `pgm_rxw_peek`, `pgm_rxw_readv`, `pgm_rxw_remove_commit`, `pgm_rxw_remove_trail`,
  `pgm_rxw_returns_string`, `pgm_rxw_state`, `pgm_rxw_update`, `pgm_rxw_update_fec`
- **Macros, values and globals.** `PGM_DISABLE_ASSERT`

### `skbuff.c`

- **Functions.** `pgm_skb_is_valid`, `pgm_skb_over_panic`, `pgm_skb_under_panic`

### `socket.c`

- **Functions.** `IsElevatedAdministrator`, `IsMemberOfAdministratorsGroup`, `pgm_bind`,
  `pgm_bind3`, `pgm_close`, `pgm_connect`, `pgm_epoll_ctl`, `pgm_getsockname`, `pgm_getsockopt`,
  `pgm_pkt_offset`, `pgm_poll_info`, `pgm_protocol_string`, `pgm_select_info`, `pgm_setsockopt`,
  `pgm_sock_type_string`, `pgm_socket`
- **Macros, values and globals.** `PGM_POLLIN`, `PGM_POLLOUT`, `SOCK_DEBUG`, `pgm_sock_list`,
  `pgm_sock_list_lock`

### `source.c`

- **Functions.** `_pgm_popcount`, `on_opt_pgmcc_feedback`, `peer_is_peer`, `peer_is_source`,
  `pgm_on_ack`, `pgm_on_deferred_nak`, `pgm_on_nak`, `pgm_on_nnak`, `pgm_on_spmr`,
  `pgm_schedule_proactive_nak`, `pgm_send`, `pgm_send_skbv`, `pgm_send_spm`, `pgm_sendv`,
  `reset_heartbeat_spm`, `reset_spmr_timer`, `send_apdu`, `send_ncf`, `send_ncf_list`, `send_odata`,
  `send_odata_copy`, `send_odatav`, `send_rdata`, `source_max_tsdu`
- **Macros, values and globals.** `PGM_DISABLE_ASSERT`, `STATE`

### `receiver.c`

- **Functions.** `_pgm_add_ack`, `_pgm_is_acker`, `_pgm_is_acker_election`, `_pgm_peer_ref`,
  `_pgm_remove_ack`, `ack_rb_ivl`, `ack_rb_state`, `cancel_skb`, `get_pgm_options`, `nak_rb_ivl`,
  `nak_rb_state`, `nak_rdata_state`, `nak_rpt_state`, `next_ack_rb_expiry`, `next_nak_rb_expiry`,
  `next_nak_rdata_expiry`, `next_nak_rpt_expiry`, `on_dlr_poll`, `on_general_poll`,
  `pgm_check_peer_state`, `pgm_flush_peers_pending`, `pgm_min_receiver_expiry`, `pgm_new_peer`,
  `pgm_on_data`, `pgm_on_ncf`, `pgm_on_peer_nak`, `pgm_on_poll`, `pgm_on_spm`,
  `pgm_peer_has_pending`, `pgm_peer_set_pending`, `pgm_peer_unref`, `pgm_set_reset_error`,
  `send_ack`, `send_nak`, `send_nak_list`, `send_parity_nak`, `send_spmr`
- **Macros, values and globals.** `PGM_DISABLE_ASSERT`

### `recv.c`

- **Functions.** `on_downstream`, `on_peer`, `on_pgm`, `on_upstream`, `pgm_recv`, `pgm_recvfrom`,
  `pgm_recvmsg`, `pgm_recvmsgv`, `recvskb`, `wait_for_event`
- **Macros, values and globals.** `PGM_CMSG_DATA`, `PGM_CMSG_FIRSTHDR`, `PGM_CMSG_LEN`,
  `PGM_CMSG_NXTHDR`, `PGM_CMSG_SPACE`, `PGM_DISABLE_ASSERT`, `_GNU_SOURCE`, `pgm_cmsghdr`

### `engine.c`

- **Functions.** `pgm_drop_superuser`, `pgm_init`, `pgm_shutdown`, `pgm_supported`
- **Macros, values and globals.** `PGM_GNUC_READ_MOSTLY`, `WSAID_WSARECVMSG`, `_BSD_SOURCE`,
  `pgm_cpu`, `pgm_is_supported`, `pgm_ref_count`

### `timer.c`

- **Functions.** `pgm_timer_check`, `pgm_timer_dispatch`, `pgm_timer_expiration`,
  `pgm_timer_prepare`

### `net.c`

- **Functions.** `pgm_sendto_hops`, `pgm_set_nonblocking`

### `rate_control.c`

- **Functions.** `pgm_rate_check`, `pgm_rate_check2`, `pgm_rate_create`, `pgm_rate_destroy`,
  `pgm_rate_remaining`, `pgm_rate_remaining2`

### `checksum.c`

- **Functions.** `do_csum_16bit`, `do_csum_32bit`, `do_csum_64bit`, `do_csum_8bit`, `do_csum_avx2`,
  `do_csum_memcpy`, `do_csum_mmx`, `do_csum_sse2`, `do_csum_sse3`, `do_csum_sse41`,
  `do_csum_vector`, `do_csumcpy_16bit`, `do_csumcpy_32bit`, `do_csumcpy_64bit`, `do_csumcpy_8bit`,
  `do_csumcpy_avx2`, `do_csumcpy_mmx`, `do_csumcpy_sse2`, `do_csumcpy_vector`, `pgm_checksum_init`,
  `pgm_compat_csum_partial`, `pgm_compat_csum_partial_copy`, `pgm_csum_block_add`, `pgm_csum_fold`,
  `pgm_inet_checksum`
- **Macros, values and globals.** `do_csum`, `do_csumcpy`

### `reed_solomon.c`

- **Functions.** `_pgm_gf_vec_addmul`, `_pgm_matinv`, `_pgm_matinv_vandermonde`, `_pgm_matmul`,
  `pgm_rs_create`, `pgm_rs_decode_parity_appended`, `pgm_rs_decode_parity_inline`, `pgm_rs_destroy`,
  `pgm_rs_encode`
- **Macros, values and globals.** `SWAP`

### `galois_tables.c`

- **Macros, values and globals.** `pgm_gfantilog`, `pgm_gflog`, `pgm_gftable`

### `wsastrerror.c`

- **Functions.** `pgm_adapter_strerror`, `pgm_win_strerror`, `pgm_wsastrerror`

### `histogram.c`

- **Functions.** `accumulate`, `bucket_index`, `get_ascii_bucket_range`, `get_bucket_size`,
  `get_peak_bucket_size`, `initialize_bucket_range`, `pgm_histogram_add`, `pgm_histogram_init`,
  `pgm_histogram_write_html_graph`, `pgm_histogram_write_html_graph_all`, `sample_set_accumulate`,
  `sample_set_total_count`, `set_bucket_range`, `write_ascii`, `write_ascii_bucket_context`,
  `write_ascii_bucket_graph`, `write_ascii_bucket_value`, `write_ascii_header`
- **Macros, values and globals.** `pgm_histograms`

### `include/impl/byteorder.h`

- **Functions.** `pgm_byteswap16`, `pgm_byteswap32`, `pgm_htonl`, `pgm_htons`, `pgm_ntohl`,
  `pgm_ntohs`

### `include/impl/checksum.h`

- **Functions.** `add32_with_carry`, `pgm_checksum_init`, `pgm_compat_csum_partial`,
  `pgm_compat_csum_partial_copy`, `pgm_csum_block_add`, `pgm_csum_fold`, `pgm_inet_checksum`
- **Macros, values and globals.** `pgm_csum_partial`, `pgm_csum_partial_copy`

### `include/impl/cpu.h`

- **Functions.** `pgm_cpuid`
- **Types.** `pgm_cpu_t`

### `include/impl/endian.h`

- **Macros, values and globals.** `PGM_BIG_ENDIAN`, `PGM_BYTE_ORDER`, `PGM_LITTLE_ENDIAN`,
  `__BIG_ENDIAN`, `__BYTE_ORDER`, `__LITTLE_ENDIAN`

### `include/impl/engine.h`


### `include/impl/errno.h`

- **Macros, values and globals.** `errno_t`

### `include/impl/fixed.h`

- **Functions.** `pgm_fp16`, `pgm_fp16div`, `pgm_fp16mul`, `pgm_fp16pow`, `pgm_fp16tou`, `pgm_fp8`,
  `pgm_fp8div`, `pgm_fp8mul`, `pgm_fp8tou`

### `include/impl/framework.h`


### `include/impl/galois.h`

- **Functions.** `pgm_gfadd`, `pgm_gfadd_equals`, `pgm_gfdiv`, `pgm_gfmul`, `pgm_gfsub`,
  `pgm_gfsub_equals`
- **Types.** `pgm_gf8_t`
- **Macros, values and globals.** `PGM_GF_ELEMENT_BITS`, `PGM_GF_ELEMENT_BYTES`, `PGM_GF_MAX`,
  `PGM_GF_NO_ELEMENTS`

### `include/impl/get_nprocs.h`

- **Functions.** `pgm_get_nprocs`

### `include/impl/getifaddrs.h`

- **Functions.** `pgm_freeifaddrs`, `pgm_getifaddrs`
- **Types.** `pgm_ifaddrs_t`
- **Macros, values and globals.** `IF_NAMESIZE`

### `include/impl/getnetbyname.h`

- **Functions.** `pgm_getnetbyname`
- **Types.** `pgm_netent_t`

### `include/impl/getnodeaddr.h`

- **Functions.** `pgm_freenodeaddr`, `pgm_get_multicast_enabled_node_addr`, `pgm_getnodeaddr`

### `include/impl/getprotobyname.h`

- **Functions.** `pgm_getprotobyname`
- **Types.** `pgm_protoent_t`

### `include/impl/hashtable.h`

- **Functions.** `pgm_hashtable_destroy`, `pgm_hashtable_insert`, `pgm_hashtable_lookup`,
  `pgm_hashtable_lookup_extended`, `pgm_hashtable_new`, `pgm_hashtable_remove`,
  `pgm_hashtable_remove_all`, `pgm_hashtable_unref`, `pgm_int_equal`, `pgm_int_hash`,
  `pgm_str_equal`, `pgm_str_hash`
- **Types.** `pgm_equalfunc_t`, `pgm_hash_t`, `pgm_hashfunc_t`, `pgm_hashtable_t`

### `include/impl/histogram.h`

- **Functions.** `pgm_histogram_add`, `pgm_histogram_add_time`, `pgm_histogram_init`,
  `pgm_histogram_write_html_graph_all`
- **Types.** `pgm_count_t`, `pgm_histogram_t`, `pgm_sample_set_t`, `pgm_sample_t`
- **Macros, values and globals.** `PGM_HISTOGRAM_COUNTS`, `PGM_HISTOGRAM_DEFINE`,
  `PGM_HISTOGRAM_TIMES`

### `include/impl/i18n.h`

- **Macros, values and globals.** `_`

### `include/impl/indextoaddr.h`

- **Functions.** `pgm_if_indextoaddr`

### `include/impl/indextoname.h`

- **Functions.** `pgm_if_indextoname`

### `include/impl/inet_lnaof.h`

- **Functions.** `pgm_inet6_lnaof`, `pgm_inet_lnaof`

### `include/impl/inet_network.h`

- **Functions.** `pgm_inet6_network`, `pgm_inet_makeaddr`, `pgm_inet_network`, `pgm_sa6_network`

### `include/impl/ip.h`

- **Types.** `pgm_ip`, `pgm_ip6_hdr`, `pgm_udphdr`
- **Macros, values and globals.** `PGM_IPOPT_CIPSO`, `PGM_IPOPT_EOL`, `PGM_IPOPT_ESO`,
  `PGM_IPOPT_LSRR`, `PGM_IPOPT_NOP`, `PGM_IPOPT_RA`, `PGM_IPOPT_RR`, `PGM_IPOPT_SATID`,
  `PGM_IPOPT_SECURITY`, `PGM_IPOPT_SSRR`, `PGM_IPOPT_TS`

### `include/impl/list.h`

- **Functions.** `pgm_list_append`, `pgm_list_delete_link`, `pgm_list_last`, `pgm_list_length`,
  `pgm_list_prepend_link`, `pgm_list_remove_link`

### `include/impl/math.h`

- **Functions.** `pgm_nearest_power`, `pgm_power2_log2`, `pgm_spaced_primes_closest`

### `include/impl/md5.h`

- **Functions.** `pgm_md5_finish_ctx`, `pgm_md5_init_ctx`, `pgm_md5_process_bytes`
- **Types.** `pgm_md5_t`

### `include/impl/mem.h`

- **Functions.** `pgm_mem_init`, `pgm_mem_shutdown`

### `include/impl/messages.h`

- **Functions.** `pgm__log`, `pgm__logv`, `pgm_debug`, `pgm_error`, `pgm_fatal`, `pgm_info`,
  `pgm_minor`, `pgm_trace`, `pgm_warn`
- **Macros, values and globals.** `pgm_assert`, `pgm_assert_cmpint`, `pgm_assert_cmpuint`,
  `pgm_assert_not_reached`, `pgm_debug`, `pgm_error`, `pgm_fatal`, `pgm_info`, `pgm_minor`,
  `pgm_return_if_fail`, `pgm_return_if_reached`, `pgm_return_val_if_fail`,
  `pgm_return_val_if_reached`, `pgm_trace`, `pgm_warn`, `pgm_warn_if_fail`, `pgm_warn_if_reached`

### `include/impl/nametoindex.h`

- **Functions.** `pgm_if_nametoindex`

### `include/impl/net.h`

- **Functions.** `pgm_sendto`, `pgm_sendto_hops`, `pgm_set_nonblocking`

### `include/impl/notify.h`

- **Functions.** `pgm_notify_clear`, `pgm_notify_destroy`, `pgm_notify_get_socket`,
  `pgm_notify_init`, `pgm_notify_is_valid`, `pgm_notify_read`, `pgm_notify_send`
- **Types.** `pgm_notify_t`
- **Macros, values and globals.** `PGM_NOTIFY_INIT`

### `include/impl/packet_parse.h`

- **Functions.** `pgm_parse_raw`, `pgm_parse_udp_encap`, `pgm_verify_ack`, `pgm_verify_nak`,
  `pgm_verify_ncf`, `pgm_verify_nnak`, `pgm_verify_poll`, `pgm_verify_polr`, `pgm_verify_spm`,
  `pgm_verify_spmr`

### `include/impl/packet_test.h`

- **Functions.** `pgm_gethostbyaddr`, `pgm_ipopt_print`, `pgm_print_packet`, `pgm_type_string`,
  `pgm_udpport_string`

### `include/impl/processor.h`

- **Macros, values and globals.** `pgm_prefetch`, `pgm_prefetchw`

### `include/impl/queue.h`

- **Functions.** `pgm_queue_is_empty`, `pgm_queue_peek_tail_link`, `pgm_queue_pop_tail_link`,
  `pgm_queue_push_head_link`, `pgm_queue_unlink`
- **Types.** `pgm_queue_t`

### `include/impl/rand.h`

- **Functions.** `pgm_rand_create`, `pgm_rand_init`, `pgm_rand_int`, `pgm_rand_int_range`,
  `pgm_rand_shutdown`, `pgm_random_int`, `pgm_random_int_range`
- **Types.** `pgm_rand_t`

### `include/impl/rate_control.h`

- **Functions.** `pgm_rate_check`, `pgm_rate_check2`, `pgm_rate_create`, `pgm_rate_destroy`,
  `pgm_rate_remaining`, `pgm_rate_remaining2`
- **Types.** `pgm_rate_t`

### `include/impl/receiver.h`

- **Functions.** `pgm_check_peer_state`, `pgm_flush_peers_pending`, `pgm_min_receiver_expiry`,
  `pgm_new_peer`, `pgm_on_data`, `pgm_on_ncf`, `pgm_on_peer_nak`, `pgm_on_poll`, `pgm_on_spm`,
  `pgm_peer_has_pending`, `pgm_peer_set_pending`, `pgm_peer_unref`, `pgm_set_reset_error`
- **Types.** `pgm_peer_t`
- **Macros, values and globals.** `PGM_PC_RECEIVER_ACKS_SENT`, `PGM_PC_RECEIVER_BYTES_RECEIVED`,
  `PGM_PC_RECEIVER_DATA_BYTES_RECEIVED`, `PGM_PC_RECEIVER_DATA_MSGS_RECEIVED`,
  `PGM_PC_RECEIVER_DUP_DATAS`, `PGM_PC_RECEIVER_DUP_SPMS`, `PGM_PC_RECEIVER_LOSSES`,
  `PGM_PC_RECEIVER_MALFORMED_NCFS`, `PGM_PC_RECEIVER_MALFORMED_ODATA`,
  `PGM_PC_RECEIVER_MALFORMED_RDATA`, `PGM_PC_RECEIVER_MALFORMED_SPMS`, `PGM_PC_RECEIVER_MAX`,
  `PGM_PC_RECEIVER_NAKS_FAILED_DATA_RETRIES_EXCEEDED`,
  `PGM_PC_RECEIVER_NAKS_FAILED_NCF_RETRIES_EXCEEDED`, `PGM_PC_RECEIVER_NAKS_FAILED_RXW_ADVANCED`,
  `PGM_PC_RECEIVER_NAK_ERRORS`, `PGM_PC_RECEIVER_NAK_FAILURES`,
  `PGM_PC_RECEIVER_NAK_FAILURES_DELIVERED`, `PGM_PC_RECEIVER_NAK_FAIL_TIME_MEAN`,
  `PGM_PC_RECEIVER_NAK_SVC_TIME_MEAN`, `PGM_PC_RECEIVER_PACKETS_DISCARDED`,
  `PGM_PC_RECEIVER_PARITY_NAKS_FAILED`, `PGM_PC_RECEIVER_PARITY_NAKS_RETRANSMITTED`,
  `PGM_PC_RECEIVER_PARITY_NAKS_SENT`, `PGM_PC_RECEIVER_PARITY_NAK_PACKETS_SENT`,
  `PGM_PC_RECEIVER_SELECTIVE_NAKS_FAILED`, `PGM_PC_RECEIVER_SELECTIVE_NAKS_RETRANSMITTED`,
  `PGM_PC_RECEIVER_SELECTIVE_NAKS_SENT`, `PGM_PC_RECEIVER_SELECTIVE_NAKS_SUPPRESSED`,
  `PGM_PC_RECEIVER_SELECTIVE_NAK_PACKETS_SENT`, `PGM_PC_RECEIVER_TRANSMIT_MEAN`

### `include/impl/reed_solomon.h`

- **Functions.** `pgm_rs_create`, `pgm_rs_decode_parity_appended`, `pgm_rs_decode_parity_inline`,
  `pgm_rs_destroy`, `pgm_rs_encode`
- **Types.** `pgm_rs_t`
- **Macros, values and globals.** `PGM_RS_DEFAULT_N`

### `include/impl/rwspinlock.h`

- **Functions.** `pgm_rwspinlock_free`, `pgm_rwspinlock_init`, `pgm_rwspinlock_reader_lock`,
  `pgm_rwspinlock_reader_trylock`, `pgm_rwspinlock_reader_unlock`, `pgm_rwspinlock_writer_lock`,
  `pgm_rwspinlock_writer_trylock`, `pgm_rwspinlock_writer_unlock`
- **Types.** `pgm_rwspinlock_t`

### `include/impl/rxw.h`

- **Functions.** `pgm_pkt_state_string`, `pgm_rxw_add`, `pgm_rxw_add_ack`, `pgm_rxw_confirm`,
  `pgm_rxw_create`, `pgm_rxw_destroy`, `pgm_rxw_dump`, `pgm_rxw_is_empty`, `pgm_rxw_is_full`,
  `pgm_rxw_lead`, `pgm_rxw_length`, `pgm_rxw_lost`, `pgm_rxw_max_length`, `pgm_rxw_next_lead`,
  `pgm_rxw_peek`, `pgm_rxw_readv`, `pgm_rxw_remove_ack`, `pgm_rxw_remove_commit`,
  `pgm_rxw_remove_trail`, `pgm_rxw_returns_string`, `pgm_rxw_size`, `pgm_rxw_state`,
  `pgm_rxw_update`, `pgm_rxw_update_fec`
- **Types.** `pgm_rxw_state_t`, `pgm_rxw_t`
- **Macros, values and globals.** `PGM_PKT_STATE_BACK_OFF`, `PGM_PKT_STATE_COMMIT_DATA`,
  `PGM_PKT_STATE_ERROR`, `PGM_PKT_STATE_HAVE_DATA`, `PGM_PKT_STATE_HAVE_PARITY`,
  `PGM_PKT_STATE_LOST_DATA`, `PGM_PKT_STATE_WAIT_DATA`, `PGM_PKT_STATE_WAIT_NCF`,
  `PGM_RXW_APPENDED`, `PGM_RXW_BOUNDS`, `PGM_RXW_DUPLICATE`, `PGM_RXW_INSERTED`,
  `PGM_RXW_MALFORMED`, `PGM_RXW_MISSING`, `PGM_RXW_OK`, `PGM_RXW_SLOW_CONSUMER`, `PGM_RXW_UNKNOWN`,
  `PGM_RXW_UPDATED`

### `include/impl/security.h`

- **Functions.** `pgm_dupenv_s`, `pgm_fopen_s`, `pgm_ftime_s`, `pgm_snprintf_s`, `pgm_sscanf_s`,
  `pgm_strerror_s`, `pgm_strncpy_s`, `pgm_vsnprintf_s`, `pgm_wcstombs_s`
- **Macros, values and globals.** `_TRUNCATE`, `pgm_snprintf_s`, `pgm_sscanf_s`

### `include/impl/slist.h`

- **Functions.** `pgm_slist_append`, `pgm_slist_free`, `pgm_slist_last`, `pgm_slist_length`,
  `pgm_slist_prepend`, `pgm_slist_prepend_link`, `pgm_slist_remove`, `pgm_slist_remove_first`
- **Types.** `pgm_slist_t`

### `include/impl/sn.h`

- **Functions.** `pgm_uint32_gt`, `pgm_uint32_gte`, `pgm_uint32_lt`, `pgm_uint32_lte`,
  `pgm_uint64_gt`, `pgm_uint64_gte`, `pgm_uint64_lt`, `pgm_uint64_lte`
- **Macros, values and globals.** `PGM_UINT32_SIGN_BIT`, `PGM_UINT64_SIGN_BIT`

### `include/impl/sockaddr.h`

- **Functions.** `pgm_gai_strerror_s`, `pgm_get_last_sock_error`, `pgm_inet_ntop`, `pgm_inet_pton`,
  `pgm_nla_to_sockaddr`, `pgm_set_last_sock_error`, `pgm_sock_strerror_s`,
  `pgm_sockaddr_block_source`, `pgm_sockaddr_cmp`, `pgm_sockaddr_family`, `pgm_sockaddr_hdrincl`,
  `pgm_sockaddr_is_addr_multicast`, `pgm_sockaddr_is_addr_unspecified`, `pgm_sockaddr_join_group`,
  `pgm_sockaddr_join_source_group`, `pgm_sockaddr_leave_group`, `pgm_sockaddr_leave_source_group`,
  `pgm_sockaddr_len`, `pgm_sockaddr_msfilter`, `pgm_sockaddr_multicast_hops`,
  `pgm_sockaddr_multicast_if`, `pgm_sockaddr_multicast_loop`, `pgm_sockaddr_nonblocking`,
  `pgm_sockaddr_ntop`, `pgm_sockaddr_pktinfo`, `pgm_sockaddr_port`, `pgm_sockaddr_prefixlen`,
  `pgm_sockaddr_pton`, `pgm_sockaddr_router_alert`, `pgm_sockaddr_scope_id`,
  `pgm_sockaddr_storage_len`, `pgm_sockaddr_to_nla`, `pgm_sockaddr_tos`,
  `pgm_sockaddr_unblock_source`
- **Macros, values and globals.** `GROUP_FILTER_SIZE`, `INVALID_SOCKET`, `IP_MSFILTER_SIZE`,
  `MSG_DONTWAIT`, `MSG_ERRQUEUE`, `PGM_SOCK_EAGAIN`, `PGM_SOCK_ECONNRESET`, `PGM_SOCK_EHOSTUNREACH`,
  `PGM_SOCK_EINTR`, `PGM_SOCK_EINVAL`, `PGM_SOCK_ENETUNREACH`, `PGM_SOCK_ENOBUFS`, `SOCKET`,
  `SOCKET_ERROR`, `closesocket`, `ioctlsocket`, `pgm_error_from_sock_errno`

### `include/impl/socket.h`

- **Functions.** `pgm_pkt_offset`
- **Types.** `pgm_sock_t`
- **Macros, values and globals.** `IP_MAX_MEMBERSHIPS`

### `include/impl/source.h`

- **Functions.** `pgm_on_ack`, `pgm_on_deferred_nak`, `pgm_on_nak`, `pgm_on_nnak`, `pgm_on_spmr`,
  `pgm_send_spm`
- **Macros, values and globals.** `PGM_PC_SOURCE_ACK_ERRORS`, `PGM_PC_SOURCE_ACK_PACKETS_RECEIVED`,
  `PGM_PC_SOURCE_BYTES_SENT`, `PGM_PC_SOURCE_CKSUM_ERRORS`, `PGM_PC_SOURCE_DATA_BYTES_SENT`,
  `PGM_PC_SOURCE_DATA_MSGS_SENT`, `PGM_PC_SOURCE_MALFORMED_NAKS`, `PGM_PC_SOURCE_MAX`,
  `PGM_PC_SOURCE_NNAK_ERRORS`, `PGM_PC_SOURCE_PACKETS_DISCARDED`,
  `PGM_PC_SOURCE_PARITY_BYTES_RETRANSMITTED`, `PGM_PC_SOURCE_PARITY_MSGS_RETRANSMITTED`,
  `PGM_PC_SOURCE_PARITY_NAKS_IGNORED`, `PGM_PC_SOURCE_PARITY_NAKS_RECEIVED`,
  `PGM_PC_SOURCE_PARITY_NAK_PACKETS_RECEIVED`, `PGM_PC_SOURCE_PARITY_NNAKS_RECEIVED`,
  `PGM_PC_SOURCE_PARITY_NNAK_PACKETS_RECEIVED`, `PGM_PC_SOURCE_SELECTIVE_BYTES_RETRANSMITTED`,
  `PGM_PC_SOURCE_SELECTIVE_MSGS_RETRANSMITTED`, `PGM_PC_SOURCE_SELECTIVE_NAKS_IGNORED`,
  `PGM_PC_SOURCE_SELECTIVE_NAKS_RECEIVED`, `PGM_PC_SOURCE_SELECTIVE_NAK_PACKETS_RECEIVED`,
  `PGM_PC_SOURCE_SELECTIVE_NNAKS_RECEIVED`, `PGM_PC_SOURCE_SELECTIVE_NNAK_PACKETS_RECEIVED`,
  `PGM_PC_SOURCE_TRANSMISSION_CURRENT_RATE`

### `include/impl/sqn_list.h`

- **Types.** `pgm_sqn_list_t`

### `include/impl/string.h`

- **Functions.** `pgm_printf_string_upper_bound`, `pgm_strconcat`, `pgm_strdup`,
  `pgm_strdup_vprintf`, `pgm_strfreev`, `pgm_string_append`, `pgm_string_append_c`,
  `pgm_string_append_printf`, `pgm_string_free`, `pgm_string_new`, `pgm_string_printf`,
  `pgm_strsplit`, `pgm_vasprintf`
- **Types.** `pgm_string_t`

### `include/impl/thread.h`

- **Functions.** `pgm_cond_broadcast`, `pgm_cond_free`, `pgm_cond_init`, `pgm_cond_signal`,
  `pgm_cond_wait`, `pgm_mutex_free`, `pgm_mutex_init`, `pgm_mutex_lock`, `pgm_mutex_trylock`,
  `pgm_mutex_unlock`, `pgm_rwlock_free`, `pgm_rwlock_init`, `pgm_rwlock_reader_lock`,
  `pgm_rwlock_reader_trylock`, `pgm_rwlock_reader_unlock`, `pgm_rwlock_writer_lock`,
  `pgm_rwlock_writer_trylock`, `pgm_rwlock_writer_unlock`, `pgm_spinlock_free`, `pgm_spinlock_init`,
  `pgm_spinlock_lock`, `pgm_spinlock_trylock`, `pgm_spinlock_unlock`, `pgm_thread_init`,
  `pgm_thread_shutdown`, `pgm_thread_yield`
- **Types.** `pgm_cond_t`, `pgm_mutex_t`, `pgm_rwlock_t`, `pgm_spinlock_t`
- **Macros, values and globals.** `PGM_ADAPTIVE_MUTEX_SPINCOUNT`, `WIN32_LEAN_AND_MEAN`

### `include/impl/ticket.h`

- **Functions.** `pgm_atomic_add16`, `pgm_atomic_compare_and_exchange32`,
  `pgm_atomic_compare_and_exchange64`, `pgm_atomic_fetch_and_add16`, `pgm_atomic_fetch_and_inc16`,
  `pgm_atomic_fetch_and_inc32`, `pgm_atomic_inc16`, `pgm_atomic_read64`, `pgm_ticket_free`,
  `pgm_ticket_init`, `pgm_ticket_is_unlocked`, `pgm_ticket_lock`, `pgm_ticket_trylock`,
  `pgm_ticket_unlock`
- **Types.** `pgm_ticket_t`
- **Macros, values and globals.** `VC_EXTRALEAN`, `WIN32_LEAN_AND_MEAN`, `pgm_tkt_ticket`,
  `pgm_tkt_user`

### `include/impl/time.h`

- **Functions.** `pgm_time_init`, `pgm_time_shutdown`
- **Types.** `pgm_time_update_func`
- **Macros, values and globals.** `pgm_time_after`, `pgm_time_after_eq`, `pgm_time_before`,
  `pgm_time_before_eq`

### `include/impl/timer.h`

- **Functions.** `pgm_timer_check`, `pgm_timer_dispatch`, `pgm_timer_expiration`, `pgm_timer_lock`,
  `pgm_timer_prepare`, `pgm_timer_unlock`

### `include/impl/tsi.h`

- **Functions.** `pgm_tsi_hash`

### `include/impl/txw.h`

- **Functions.** `pgm_txw_add`, `pgm_txw_create`, `pgm_txw_get_unfolded_checksum`,
  `pgm_txw_inc_retransmit_count`, `pgm_txw_is_empty`, `pgm_txw_is_full`, `pgm_txw_lead`,
  `pgm_txw_lead_atomic`, `pgm_txw_length`, `pgm_txw_max_length`, `pgm_txw_next_lead`,
  `pgm_txw_peek`, `pgm_txw_retransmit_is_empty`, `pgm_txw_retransmit_push`,
  `pgm_txw_retransmit_remove_head`, `pgm_txw_retransmit_try_peek`, `pgm_txw_set_unfolded_checksum`,
  `pgm_txw_shutdown`, `pgm_txw_size`, `pgm_txw_trail`, `pgm_txw_trail_atomic`
- **Types.** `pgm_txw_state_t`, `pgm_txw_t`

### `include/impl/wsastrerror.h`

- **Functions.** `pgm_adapter_strerror`, `pgm_win_strerror`, `pgm_wsastrerror`

### `include/pgm/atomic.h`

- **Functions.** `pgm_atomic_add32`, `pgm_atomic_dec32`, `pgm_atomic_exchange_and_add32`,
  `pgm_atomic_inc32`, `pgm_atomic_read32`, `pgm_atomic_write32`

### `include/pgm/engine.h`

- **Functions.** `pgm_drop_superuser`, `pgm_init`, `pgm_shutdown`, `pgm_supported`

### `include/pgm/error.h`

- **Functions.** `pgm_clear_error`, `pgm_error_free`, `pgm_error_from_eai_errno`,
  `pgm_error_from_errno`, `pgm_error_from_h_errno`, `pgm_error_from_win_errno`,
  `pgm_error_from_wsa_errno`, `pgm_prefix_error`, `pgm_propagate_error`, `pgm_set_error`
- **Types.** `pgm_error_t`
- **Macros, values and globals.** `PGM_ERROR_ADDRFAMILY`, `PGM_ERROR_AFNOSUPPORT`,
  `PGM_ERROR_AGAIN`, `PGM_ERROR_BADE`, `PGM_ERROR_BADF`, `PGM_ERROR_BOUNDS`, `PGM_ERROR_CKSUM`,
  `PGM_ERROR_CONNRESET`, `PGM_ERROR_DOMAIN_ENGINE`, `PGM_ERROR_DOMAIN_HTTP`, `PGM_ERROR_DOMAIN_IF`,
  `PGM_ERROR_DOMAIN_PACKET`, `PGM_ERROR_DOMAIN_RECV`, `PGM_ERROR_DOMAIN_SNMP`,
  `PGM_ERROR_DOMAIN_SOCKET`, `PGM_ERROR_DOMAIN_TIME`, `PGM_ERROR_FAIL`, `PGM_ERROR_FAILED`,
  `PGM_ERROR_FAULT`, `PGM_ERROR_INPROGRESS`, `PGM_ERROR_INTR`, `PGM_ERROR_INVAL`, `PGM_ERROR_MFILE`,
  `PGM_ERROR_NFILE`, `PGM_ERROR_NOBUFS`, `PGM_ERROR_NODATA`, `PGM_ERROR_NODEV`, `PGM_ERROR_NOENT`,
  `PGM_ERROR_NOMEM`, `PGM_ERROR_NONAME`, `PGM_ERROR_NONET`, `PGM_ERROR_NOPROTOOPT`,
  `PGM_ERROR_NOSYS`, `PGM_ERROR_NOTUNIQ`, `PGM_ERROR_NXIO`, `PGM_ERROR_PERM`, `PGM_ERROR_PROCLIM`,
  `PGM_ERROR_PROTO`, `PGM_ERROR_RANGE`, `PGM_ERROR_SERVICE`, `PGM_ERROR_SOCKTNOSUPPORT`,
  `PGM_ERROR_SYSNOTAREADY`, `PGM_ERROR_SYSTEM`, `PGM_ERROR_VERNOTSUPPORTED`, `PGM_ERROR_XDEV`

### `include/pgm/gsi.h`

- **Functions.** `pgm_gsi_create_from_addr`, `pgm_gsi_create_from_data`,
  `pgm_gsi_create_from_hostname`, `pgm_gsi_create_from_string`, `pgm_gsi_equal`, `pgm_gsi_print`,
  `pgm_gsi_print_r`
- **Types.** `pgm_gsi_t`
- **Macros, values and globals.** `PGM_GSISTRLEN`, `PGM_GSI_INIT`

### `include/pgm/if.h`

- **Functions.** `pgm_if_print_all`

### `include/pgm/in.h`

- **Types.** `group_filter`, `group_req`, `group_source_req`

### `include/pgm/list.h`

- **Types.** `pgm_list_t`

### `include/pgm/macros.h`

- **Macros, values and globals.** `ABS`, `CLAMP`, `FALSE`, `MAX`, `MIN`, `PGM_BEGIN_DECLS`,
  `PGM_END_DECLS`, `PGM_GNUC_ALLOC_SIZE`, `PGM_GNUC_ALLOC_SIZE2`, `PGM_GNUC_CACHELINE_ALIGNED`,
  `PGM_GNUC_CONST`, `PGM_GNUC_FORMAT`, `PGM_GNUC_INTERNAL`, `PGM_GNUC_MALLOC`, `PGM_GNUC_NORETURN`,
  `PGM_GNUC_NULL_TERMINATED`, `PGM_GNUC_PRINTF`, `PGM_GNUC_PURE`, `PGM_GNUC_READ_MOSTLY`,
  `PGM_GNUC_SCANF`, `PGM_GNUC_UNUSED`, `PGM_GNUC_WARN_UNUSED_RESULT`, `PGM_LIKELY`,
  `PGM_N_ELEMENTS`, `PGM_OFFSETOF`, `PGM_PASTE`, `PGM_PASTE_ARGS`, `PGM_STATIC_ASSERT`,
  `PGM_UNLIKELY`, `TRUE`

### `include/pgm/mem.h`

- **Functions.** `pgm_free`, `pgm_malloc`, `pgm_malloc0`, `pgm_malloc0_n`, `pgm_malloc_n`,
  `pgm_memdup`, `pgm_realloc`
- **Macros, values and globals.** `pgm_alloca`, `pgm_new`, `pgm_new0`, `pgm_newa`

### `include/pgm/messages.h`

- **Functions.** `pgm_log_set_handler`, `pgm_messages_init`, `pgm_messages_shutdown`
- **Types.** `pgm_log_func_t`
- **Macros, values and globals.** `PGM_LOG_LEVEL_DEBUG`, `PGM_LOG_LEVEL_ERROR`,
  `PGM_LOG_LEVEL_FATAL`, `PGM_LOG_LEVEL_MINOR`, `PGM_LOG_LEVEL_NORMAL`, `PGM_LOG_LEVEL_TRACE`,
  `PGM_LOG_LEVEL_WARNING`, `PGM_LOG_ROLE_CONFIGURATION`, `PGM_LOG_ROLE_CONGESTION_CONTROL`,
  `PGM_LOG_ROLE_FEC`, `PGM_LOG_ROLE_MEMORY`, `PGM_LOG_ROLE_NAK`, `PGM_LOG_ROLE_NETWORK`,
  `PGM_LOG_ROLE_RATE_CONTROL`, `PGM_LOG_ROLE_RX_WINDOW`, `PGM_LOG_ROLE_SESSION`,
  `PGM_LOG_ROLE_TX_WINDOW`

### `include/pgm/msgv.h`

- **Types.** `pgm_iovec`, `pgm_msgv_t`

### `include/pgm/packet.h`

- **Types.** `pgm_ack`, `pgm_data`, `pgm_header`, `pgm_nak`, `pgm_nak6`, `pgm_opt6_path_nla`,
  `pgm_opt6_pgmcc_data`, `pgm_opt6_pgmcc_feedback`, `pgm_opt6_redirect`, `pgm_opt_cr`,
  `pgm_opt_crqst`, `pgm_opt_curr_tgsize`, `pgm_opt_fin`, `pgm_opt_fragment`, `pgm_opt_header`,
  `pgm_opt_join`, `pgm_opt_length`, `pgm_opt_nak_bo_ivl`, `pgm_opt_nak_bo_rng`, `pgm_opt_nak_list`,
  `pgm_opt_nbr_unreach`, `pgm_opt_parity_grp`, `pgm_opt_parity_prm`, `pgm_opt_path_nla`,
  `pgm_opt_pgmcc_data`, `pgm_opt_pgmcc_feedback`, `pgm_opt_redirect`, `pgm_opt_rst`, `pgm_opt_syn`,
  `pgm_poll`, `pgm_poll6`, `pgm_polr`, `pgm_spm`, `pgm_spm6`, `pgm_type_e`
- **Macros, values and globals.** `AFI_IP`, `AFI_IP6`, `DEFAULT_DATA_DESTINATION_PORT`,
  `DEFAULT_DATA_SOURCE_PORT`, `DEFAULT_UDP_ENCAP_MCAST_PORT`, `DEFAULT_UDP_ENCAP_UCAST_PORT`,
  `IPPROTO_PGM`, `PGM_ACK`, `PGM_IS_DOWNSTREAM`, `PGM_IS_PEER`, `PGM_IS_UPSTREAM`, `PGM_MAX`,
  `PGM_MAX_APDU`, `PGM_MAX_FRAGMENTS`, `PGM_NAK`, `PGM_NCF`, `PGM_NNAK`, `PGM_ODATA`, `PGM_OPT_CR`,
  `PGM_OPT_CRQST`, `PGM_OPT_CRQST_NEL`, `PGM_OPT_CRQST_NEP`, `PGM_OPT_CRQST_RXP`, `PGM_OPT_CR_NEL`,
  `PGM_OPT_CR_NEP`, `PGM_OPT_CR_RXP`, `PGM_OPT_CURR_TGSIZE`, `PGM_OPT_END`, `PGM_OPT_FIN`,
  `PGM_OPT_FRAGMENT`, `PGM_OPT_INVALID`, `PGM_OPT_JOIN`, `PGM_OPT_LENGTH`, `PGM_OPT_MASK`,
  `PGM_OPT_NAK_BO_IVL`, `PGM_OPT_NAK_BO_RNG`, `PGM_OPT_NAK_LIST`, `PGM_OPT_NBR_UNREACH`,
  `PGM_OPT_NETWORK`, `PGM_OPT_PARITY`, `PGM_OPT_PARITY_GRP`, `PGM_OPT_PARITY_PRM`,
  `PGM_OPT_PATH_NLA`, `PGM_OPT_PGMCC_DATA`, `PGM_OPT_PGMCC_FEEDBACK`, `PGM_OPT_PRESENT`,
  `PGM_OPT_REDIRECT`, `PGM_OPT_RST`, `PGM_OPT_SYN`, `PGM_OPT_VAR_PKTLEN`, `PGM_OPX_DISCARD`,
  `PGM_OPX_IGNORE`, `PGM_OPX_INVALIDATE`, `PGM_OPX_MASK`, `PGM_OP_ENCODED`, `PGM_OP_ENCODED_NULL`,
  `PGM_PARITY_PRM_MASK`, `PGM_PARITY_PRM_OND`, `PGM_PARITY_PRM_PRO`, `PGM_POLL`, `PGM_POLL_DLR`,
  `PGM_POLL_GENERAL`, `PGM_POLR`, `PGM_RDATA`, `PGM_SPM`, `PGM_SPMR`, `_IP_FIRSTFOUR_ONLY`

### `include/pgm/pgm.h`


### `include/pgm/skbuff.h`

- **Functions.** `__pgm_skb_pull`, `pgm_alloc_skb`, `pgm_free_skb`, `pgm_skb_copy`, `pgm_skb_get`,
  `pgm_skb_headroom`, `pgm_skb_is_valid`, `pgm_skb_over_panic`, `pgm_skb_pull`, `pgm_skb_put`,
  `pgm_skb_reserve`, `pgm_skb_tailroom`, `pgm_skb_under_panic`, `pgm_skb_zero_pad`
- **Types.** `pgm_sk_buff_t`
- **Macros, values and globals.** `of_apdu_first_sqn`, `of_apdu_len`, `of_frag_offset`

### `include/pgm/socket.h`

- **Functions.** `pgm_addrinfo_to_string`, `pgm_bind`, `pgm_bind3`, `pgm_close`, `pgm_connect`,
  `pgm_epoll_ctl`, `pgm_family_string`, `pgm_freeaddrinfo`, `pgm_getaddrinfo`, `pgm_getsockname`,
  `pgm_getsockopt`, `pgm_gsr_to_string`, `pgm_poll_info`, `pgm_recv`, `pgm_recvfrom`, `pgm_recvmsg`,
  `pgm_recvmsgv`, `pgm_select_info`, `pgm_send`, `pgm_send_skbv`, `pgm_sendv`, `pgm_setsockopt`,
  `pgm_socket`, `pgm_wsapoll_info`
- **Types.** `pgm_addrinfo_t`, `pgm_fecinfo_t`, `pgm_group_source_req`, `pgm_interface_req_t`,
  `pgm_pgmccinfo_t`, `pgm_sock_t`, `pgm_sockaddr_t`
- **Macros, values and globals.** `IP_MULTICAST`, `PGM_ABORT_ON_RESET`, `PGM_ACK_SOCK`,
  `PGM_AMBIENT_SPM`, `PGM_BLOCK_SOURCE`, `PGM_BUS_SOCKET_READ_COUNT`, `PGM_BUS_SOCKET_WRITE_COUNT`,
  `PGM_HAS_IR_ADDRESS`, `PGM_HEARTBEAT_SPM`, `PGM_IO_STATUS_CONGESTION`, `PGM_IO_STATUS_EOF`,
  `PGM_IO_STATUS_ERROR`, `PGM_IO_STATUS_FIN`, `PGM_IO_STATUS_NORMAL`, `PGM_IO_STATUS_RATE_LIMITED`,
  `PGM_IO_STATUS_RESET`, `PGM_IO_STATUS_TIMER_PENDING`, `PGM_IO_STATUS_WOULD_BLOCK`,
  `PGM_IP_ROUTER_ALERT`, `PGM_JOIN_GROUP`, `PGM_JOIN_SOURCE_GROUP`, `PGM_LEAVE_GROUP`,
  `PGM_LEAVE_SOURCE_GROUP`, `PGM_MSFILTER`, `PGM_MSS`, `PGM_MSSS`, `PGM_MTU`, `PGM_MULTICAST_HOPS`,
  `PGM_MULTICAST_LOOP`, `PGM_NAK_BO_IVL`, `PGM_NAK_DATA_RETRIES`, `PGM_NAK_NCF_RETRIES`,
  `PGM_NAK_RDATA_IVL`, `PGM_NAK_RPT_IVL`, `PGM_NOBLOCK`, `PGM_ODATA_MAX_RTE`, `PGM_PASSIVE`,
  `PGM_PDU`, `PGM_PEER_EXPIRY`, `PGM_PENDING_SOCK`, `PGM_RATE_REMAIN`, `PGM_RDATA_MAX_RTE`,
  `PGM_RECV_ONLY`, `PGM_RECV_SOCK`, `PGM_RECV_SOCKET_READ_COUNT`, `PGM_RECV_SOCKET_WRITE_COUNT`,
  `PGM_REPAIR_SOCK`, `PGM_RXW_BYTES`, `PGM_RXW_MAX_RTE`, `PGM_RXW_SECS`, `PGM_RXW_SQNS`,
  `PGM_SEND_GROUP`, `PGM_SEND_ONLY`, `PGM_SEND_SOCK`, `PGM_SEND_SOCKET_READ_COUNT`,
  `PGM_SEND_SOCKET_WRITE_COUNT`, `PGM_SPMR_EXPIRY`, `PGM_TIME_REMAIN`, `PGM_TOS`, `PGM_TXW_BYTES`,
  `PGM_TXW_MAX_RTE`, `PGM_TXW_SECS`, `PGM_TXW_SQNS`, `PGM_UDP_ENCAP_MCAST_PORT`,
  `PGM_UDP_ENCAP_UCAST_PORT`, `PGM_UNBLOCK_SOURCE`, `PGM_UNCONTROLLED_ODATA`,
  `PGM_UNCONTROLLED_RDATA`, `PGM_USE_CR`, `PGM_USE_FEC`, `PGM_USE_PGMCC`

### `include/pgm/time.h`

- **Types.** `pgm_time_since_epoch_func`, `pgm_time_t`
- **Macros, values and globals.** `PGM_TIME_FORMAT`, `pgm_msecs`, `pgm_nsecs`, `pgm_secs`,
  `pgm_to_msecs`, `pgm_to_msecsf`, `pgm_to_nsecs`, `pgm_to_nsecsf`, `pgm_to_secs`, `pgm_to_secsf`,
  `pgm_to_usecs`, `pgm_to_usecsf`, `pgm_usecs`

### `include/pgm/tsi.h`

- **Functions.** `pgm_tsi_equal`, `pgm_tsi_print`, `pgm_tsi_print_r`
- **Types.** `pgm_tsi_t`
- **Macros, values and globals.** `PGM_TSISTRLEN`, `PGM_TSI_INIT`

### `include/pgm/types.h`

- **Macros, values and globals.** `PGM_BOOL_DEFINED`, `PGM_INLINE_DEFINED`, `PGM_IN_PORT_T_DEFINED`,
  `PGM_RESTRICT_DEFINED`, `PGM_SA_FAMILY_T_DEFINED`, `PGM_SSIZE_T_DEFINED`, `bool`, `in_port_t`,
  `inline`, `pgm_bool_t`, `restrict`, `sa_family_t`, `ssize_t`

### `include/pgm/version.h`


### `include/pgm/winint.h`

- **Types.** `int16_t`, `int32_t`, `int64_t`, `int8_t`, `int_fast16_t`, `int_fast32_t`,
  `int_fast64_t`, `int_fast8_t`, `int_least16_t`, `int_least32_t`, `int_least64_t`, `int_least8_t`,
  `intmax_t`, `uint16_t`, `uint32_t`, `uint64_t`, `uint8_t`, `uint_fast16_t`, `uint_fast32_t`,
  `uint_fast64_t`, `uint_fast8_t`, `uint_least16_t`, `uint_least32_t`, `uint_least64_t`,
  `uint_least8_t`, `uintmax_t`
- **Macros, values and globals.** `INT16_C`, `INT16_MAX`, `INT16_MIN`, `INT32_C`, `INT32_MAX`,
  `INT32_MIN`, `INT64_C`, `INT64_MAX`, `INT64_MIN`, `INT8_C`, `INT8_MAX`, `INT8_MIN`, `INTMAX_C`,
  `INTMAX_MAX`, `INTMAX_MIN`, `INTPTR_MAX`, `INTPTR_MIN`, `INT_FAST16_MAX`, `INT_FAST16_MIN`,
  `INT_FAST32_MAX`, `INT_FAST32_MIN`, `INT_FAST64_MAX`, `INT_FAST64_MIN`, `INT_FAST8_MAX`,
  `INT_FAST8_MIN`, `INT_LEAST16_MAX`, `INT_LEAST16_MIN`, `INT_LEAST32_MAX`, `INT_LEAST32_MIN`,
  `INT_LEAST64_MAX`, `INT_LEAST64_MIN`, `INT_LEAST8_MAX`, `INT_LEAST8_MIN`, `PTRDIFF_MAX`,
  `PTRDIFF_MIN`, `SIG_ATOMIC_MAX`, `SIG_ATOMIC_MIN`, `SIZE_MAX`, `UINT16_C`, `UINT16_MAX`,
  `UINT32_C`, `UINT32_MAX`, `UINT64_C`, `UINT64_MAX`, `UINT8_C`, `UINT8_MAX`, `UINTMAX_C`,
  `UINTMAX_MAX`, `UINTPTR_MAX`, `UINT_FAST16_MAX`, `UINT_FAST32_MAX`, `UINT_FAST64_MAX`,
  `UINT_FAST8_MAX`, `UINT_LEAST16_MAX`, `UINT_LEAST32_MAX`, `UINT_LEAST64_MAX`, `UINT_LEAST8_MAX`,
  `WCHAR_MAX`, `WCHAR_MIN`, `WINT_MAX`, `WINT_MIN`

### `include/pgm/wininttypes.h`

- **Macros, values and globals.** `PRIX16`, `PRIX32`, `PRIX64`, `PRIX8`, `PRIXFAST16`, `PRIXFAST32`,
  `PRIXFAST64`, `PRIXFAST8`, `PRIXLEAST16`, `PRIXLEAST32`, `PRIXLEAST64`, `PRIXLEAST8`, `PRIXMAX`,
  `PRIXPTR`, `PRId16`, `PRId32`, `PRId64`, `PRId8`, `PRIdFAST16`, `PRIdFAST32`, `PRIdFAST64`,
  `PRIdFAST8`, `PRIdLEAST16`, `PRIdLEAST32`, `PRIdLEAST64`, `PRIdLEAST8`, `PRIdMAX`, `PRIdPTR`,
  `PRIi16`, `PRIi32`, `PRIi64`, `PRIi8`, `PRIiFAST16`, `PRIiFAST32`, `PRIiFAST64`, `PRIiFAST8`,
  `PRIiLEAST16`, `PRIiLEAST32`, `PRIiLEAST64`, `PRIiLEAST8`, `PRIiMAX`, `PRIiPTR`, `PRIo16`,
  `PRIo32`, `PRIo64`, `PRIo8`, `PRIoFAST16`, `PRIoFAST32`, `PRIoFAST64`, `PRIoFAST8`, `PRIoLEAST16`,
  `PRIoLEAST32`, `PRIoLEAST64`, `PRIoLEAST8`, `PRIoMAX`, `PRIoPTR`, `PRIu16`, `PRIu32`, `PRIu64`,
  `PRIu8`, `PRIuFAST16`, `PRIuFAST32`, `PRIuFAST64`, `PRIuFAST8`, `PRIuLEAST16`, `PRIuLEAST32`,
  `PRIuLEAST64`, `PRIuLEAST8`, `PRIuMAX`, `PRIuPTR`, `PRIx16`, `PRIx32`, `PRIx64`, `PRIx8`,
  `PRIxFAST16`, `PRIxFAST32`, `PRIxFAST64`, `PRIxFAST8`, `PRIxLEAST16`, `PRIxLEAST32`,
  `PRIxLEAST64`, `PRIxLEAST8`, `PRIxMAX`, `PRIxPTR`, `SCNd16`, `SCNd32`, `SCNd64`, `SCNd8`,
  `SCNdFAST16`, `SCNdFAST32`, `SCNdFAST64`, `SCNdFAST8`, `SCNdLEAST16`, `SCNdLEAST32`,
  `SCNdLEAST64`, `SCNdLEAST8`, `SCNdMAX`, `SCNdPTR`, `SCNi16`, `SCNi32`, `SCNi64`, `SCNi8`,
  `SCNiFAST16`, `SCNiFAST32`, `SCNiFAST64`, `SCNiFAST8`, `SCNiLEAST16`, `SCNiLEAST32`,
  `SCNiLEAST64`, `SCNiLEAST8`, `SCNiMAX`, `SCNiPTR`, `SCNo16`, `SCNo32`, `SCNo64`, `SCNo8`,
  `SCNoFAST16`, `SCNoFAST32`, `SCNoFAST64`, `SCNoFAST8`, `SCNoLEAST16`, `SCNoLEAST32`,
  `SCNoLEAST64`, `SCNoLEAST8`, `SCNoMAX`, `SCNoPTR`, `SCNu16`, `SCNu32`, `SCNu64`, `SCNu8`,
  `SCNuFAST16`, `SCNuFAST32`, `SCNuFAST64`, `SCNuFAST8`, `SCNuLEAST16`, `SCNuLEAST32`,
  `SCNuLEAST64`, `SCNuLEAST8`, `SCNuMAX`, `SCNuPTR`, `SCNx16`, `SCNx32`, `SCNx64`, `SCNx8`,
  `SCNxFAST16`, `SCNxFAST32`, `SCNxFAST64`, `SCNxFAST8`, `SCNxLEAST16`, `SCNxLEAST32`,
  `SCNxLEAST64`, `SCNxLEAST8`, `SCNxMAX`, `SCNxPTR`

### `include/pgm/zinttypes.h`

- **Macros, values and globals.** `PRIzX`, `PRIzd`, `PRIzi`, `PRIzo`, `PRIzu`, `PRIzx`

### Generated production inputs

`version_generator.py` provides the version constants materialized as
`version.cc` at import. Keep the pinned outputs and license notice.
CMake generates the active-platform configuration header from the
checked-in template. Its definitions and architecture branches are
caught by the compile inventory rather than the upstream header index.

## Z header coverage

The groups reconcile all source headers of each Z layer with their
planned use or the reason no corresponding OpenPGM facility moves to
them. The [adoption map](adoption.md) records the matching API and the
residual protocol semantics. Source and interface checks establish the
mapping. Runtime acceptance runs at the stage handoffs.

### zu

- **Adopted in value, byte, formatting and view paths.**
  `ZuArray.hh`, `ZuArrayFn.hh`, `ZuAssert.hh`, `ZuBitmap.hh`, `ZuBox.hh`, `ZuByteSwap.hh`,
  `ZuCmp.hh`, `ZuEquiv.hh`, `ZuFmt.hh`, `ZuHash.hh`, `ZuHex.hh`, `ZuICmp.hh`, `ZuInt.hh`,
  `ZuIntrin.hh`, `ZuInvoke.hh`, `ZuIter.hh`, `ZuLib.hh`, `ZuPP.hh`, `ZuPrint.hh`, `ZuSpan.hh`,
  `ZuString.hh`, `ZuStringFn.hh`, `ZuTime.hh`, `ZuTokenizer.hh`, `ZuTraits.hh`, `ZuTuple.hh`,
  `ZuUTF.hh`, `Zu_aton.hh`, `Zu_ntoa.hh`.
- **Used through Z object ownership, variants, tests or I/O, including the existing Zi status path.**
  `ZuIOResult.hh`, `ZuObject.hh`, `ZuPolymorph.hh`, `ZuRef.hh`, `ZuUnion.hh`, `ZuTest.hh`,
  `ZuTestUtil.hh`.
- **Compile-time and representation helpers screened against explicit PGM layout and typed access.**
  `ZuAlt.hh`, `ZuBitStream.hh`, `ZuBitfield.hh`, `ZuDeduce.hh`, `ZuDerive.hh`, `ZuElem.hh`,
  `ZuFnName.hh`, `ZuLargest.hh`, `ZuMArray.hh`, `ZuMostAligned.hh`, `ZuNorm.hh`,
  `ZuObjectTraits.hh`, `ZuPtr.hh`, `ZuReserved.hh`, `ZuSeq.hh`, `ZuStruct.hh`, `ZuSwitch.hh`,
  `ZuTL.hh`, `ZuUnroll.hh`, `ZuVArray.hh`.
- **No corresponding production encoding, decimal format, civil-time, generic matching or collection transformation in the pinned backend.**
  `ZuBase32.hh`, `ZuBase64.hh`, `ZuBase64URL.hh`, `ZuDateTime.hh`, `ZuDecimal.hh`,
  `ZuDecimalFn.hh`, `ZuDemangle.hh`, `ZuFP.hh`, `ZuFP_.hh`, `ZuID.hh`, `ZuJoin.hh`,
  `ZuLambdaTraits.hh`, `ZuMatcher.hh`, `ZuPercent.hh`, `ZuSearch.hh`, `ZuSemVer.hh`, `ZuSort.hh`,
  `ZuStdString.hh`, `ZuStream.hh`, `ZuVStream.hh`.

### zm

- **Adopted allocation, intrusive ownership, timing, dispatch and synchronization facilities.**
  `ZmAlloc.hh`, `ZmAllocator.hh`, `ZmAssert.hh`, `ZmAtomic.hh`, `ZmBlock.hh`, `ZmCondition.hh`,
  `ZmEngine.hh`, `ZmFn.hh`, `ZmFn_.hh`, `ZmGuard.hh`, `ZmHash.hh`, `ZmHashMgr.hh`, `ZmHeap.hh`,
  `ZmLHash.hh`, `ZmLib.hh`, `ZmList.hh`, `ZmLocal.hh`, `ZmLock.hh`, `ZmLockTraits.hh`,
  `ZmNoLock.hh`, `ZmNode.hh`, `ZmNodeFn.hh`, `ZmObject.hh`, `ZmPLock.hh`, `ZmPlatform.hh`,
  `ZmPQueue.hh`, `ZmRandom.hh`, `ZmRef.hh`, `ZmRWLock.hh`, `ZmScheduler.hh`, `ZmScratch.hh`,
  `ZmSemaphore.hh`, `ZmSingleton.hh`, `ZmSpecific.hh`, `ZmSpinLock.hh`, `ZmThread.hh`,
  `ZmTime.hh`, `ZmTimeInterval.hh`, `ZmTopology.hh`, `ZmVHeap.hh`.
- **Facilities kept at the existing owner or compared with a PGM-specific path.**
  `ZmBackoff.hh`, `ZmBitmap.hh`, `ZmObjectDebug.hh`, `ZmPolymorph.hh`, `ZmRBTree.hh`, `ZmRing.hh`,
  `ZmRingFn.hh`, `ZmStackAvail.hh`, `ZmTimeout.hh`, `ZtcHash.hh`, `ZtcHeap.hh`, `ZtcQueue.hh`,
  `ZtcThread.hh`, `ZtcTypes.hh`.
- **No independent PGM cache, code registry, processing context, generic stack or backtrace service to preserve. Diagnostics use the shared event path.**
  `ZmBackTrace.hh`, `ZmBackTrace_.hh`, `ZmBackTrace_print.hh`, `ZmBackTracer.hh`, `ZmCache.hh`,
  `ZmCacheStats.hh`, `ZmCleanup.hh`, `ZmCodec.hh`, `ZmContext.hh`, `ZmDemangle.hh`, `ZmGlobal.hh`,
  `ZmPolyCache.hh`, `ZmPolyHash.hh`, `ZmQueue.hh`, `ZmStack.hh`, `ZmTrap.hh`.

### zt

- **Adopted sized storage, text, scratch, enums and formatting.**
  `ZtArray.hh`, `ZtBuiltin.hh`, `ZtEnum.hh`, `ZtFmt.hh`, `ZtHexDump.hh`, `ZtIconv.hh`,
  `ZtScratch.hh`, `ZtString.hh`.
- **Compared with PGM slot, mask and retirement semantics. Use a sized ZtArray and preserve the PGM advancement rules.**
  `ZtBitWindow.hh`, `ZtBitmap.hh`, `ZtWindow.hh`.
- **No new PGM regex, name-transform, timezone, quoting or boolean CLI format. Existing parsing and diagnostics have specific replacements in the map.**
  `ZtBytesFmt.hh`, `ZtCase.hh`, `ZtDemangle.hh`, `ZtLib.hh`, `ZtPlatform.hh`, `ZtQuote.hh`,
  `ZtRegex.hh`, `ZtScanBool.hh`, `ZtTimeZone.hh`, `ZtcRAGMap.hh`.

### ze

- **Adopted event, severity and native-error interfaces.**
  `ZeLib.hh`, `ZePlatform.hh`.

### zf

- **Adopted configuration and typed field integration. Keep tree loading at the caller.**
  `ZfCf.hh`, `ZfStruct.hh`, `ZfTree.hh`, `ZfTreeLoad.hh`, `ZfTuple.hh`, `ZfLib.hh`.
- **No PGM-owned textual or alternate encoding input. The generic config entry passes an AnyNode and the wire parser remains binary PGM.**
  `ZfASN1.hh`, `ZfCBOR.hh`, `ZfCLI.hh`, `ZfCSV.hh`, `ZfDBUS.hh`, `ZfJSON.hh`, `ZfTOML.hh`,
  `ZfURI.hh`, `ZfXML.hh`, `ZfXMLCore.hh`, `ZfXMLWriter.hh`, `ZfYAML.hh`.

### zi

- **Adopted or evaluated at the buffer, connection and provider boundary.**
  `ZiAssert.hh`, `ZiFile.hh`, `ZiHashTune.hh`, `ZiHeapTune.hh`, `ZiIOBuf.hh`, `ZiIOContext.hh`,
  `ZiIP.hh`, `ZiLib.hh`, `ZiLog.hh`, `ZiModule.hh`, `ZiMultiplex.hh`, `ZiMxConfig.hh`,
  `ZiMxEpoll.hh`, `ZiMxIOCP.hh`, `ZiMxParams.hh`, `ZiPlatform.hh`, `ZiResolver.hh`, `ZiRx.hh`,
  `ZiRxStream.hh`, `ZiTx.hh`, `ZiTxStream.hh`, `ZtcMx.hh`, `ZtcPool.hh`.
- **Keep workload service through existing owners or remove the adapter use.**
  `ZiEventLoop.hh`, `ZiRing.hh`, `ZiRingParams.hh`, `ZiStackParams.hh`, `ZiThreadParams.hh`,
  `ZtcHub.hh`, `ZtcLink.hh`.
- **No PGM-owned daemon, PID file, directory traversal or program-control path.**
  `ZiCSV.hh`, `ZiDaemon.hh`, `ZiDir.hh`, `ZiFileTxStream.hh`, `ZiGlob.hh`, `ZiPIDFile.hh`,
  `ZiProgram.hh`.
