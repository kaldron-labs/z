# 079 · Trailing underscores on functions

## Zgrpc repair

[ZgrpcHTTP.hh](../../../zgrpc/src/ZgrpcHTTP.hh) now exposes `send`, `sendRaw`,
`drain`, `end` and `finish`. The internal operations `attach`, `queued`,
`seal` and `fail` also use bare names. The parser overloads `input` for
reading and installing the input. [MultiBuilder](../../../zgrpc/src/ZgrpcMulti.hh),
the client and server, tests and source documentation use the new names.
This breaks source compatibility. There are no forwarding aliases.

Two suffixes remain. The request and response builders seal the queue in
`end()` and `finish()`. Once production drains, `productionDrained()` calls
`BodyBuilder::end_()` or `BodyBuilder::finish_()` to complete the body.
[CallToken](../../../zgrpc/src/ZgrpcCall.hh) separately pairs dispatchers
with Tx implementations.

## Audit

The scan covered 1,275 tracked C and C++ files in the 24 modules below,
including tests, examples, utilities and packet backends. Universal Ctags
indexed definitions and prototypes. A text search supplemented the index
for templates and macro-heavy code. I compared names with their enclosing
scope and inspected representative callers, including inherited hooks.
A missing same-scope wrapper alone cannot establish a violation. See the
[naming rules](../../../docs/style.md#trailing-underscores).

The following are follow-up findings outside the repair. Paths identify
declarations or definitions. Each row gives the reason to consider a bare
name. This is a prioritised review, not an exhaustive classification of
every template instantiation or callback.

| Module and source | Function | Evidence |
| --- | --- | --- |
| [zutcp](../../../zutcp/src/ZutcpCxn.hh) | `disarmPTO_` | Clears timer state directly. The checked wrapper is for `cancelPTO_`. |
| [zfb](../../../zfb/src/Zfb.hh) | `ioGrow_` | Standalone growth policy passed as a template argument to realloc. |
| [zgrpc](../../../zgrpc/src/ZgrpcMeta.cc) | `MetaRx::application_` | Both typed and untyped header paths call the metadata handler directly. |
| [zdbus](../../../zdbus/src/ZdbusAuth.cc) | `Auth::reply_` | Local reply processing in the authentication state machine. |
| [zdb](../../../zdb/src/Zdb.hh) | `AnyTable::cmpUN_` | Static comparison shared by row operations. |
| [zdb_sl](../../../zdb_sl/src/ZdbSL.cc) | `StoreTbl::statements_` | Statement preparation called directly during open. Check related startup steps together. |
| [zdf](../../../zdf_db/src/ZdfDBTable.hh) | `WrRef::stop_` | Assignment and destruction stop the referenced writer. The bare method belongs to the writer. |
| [ztc](../../../ztc/src/ZtcApp.hh) | `App::active_` | Reads engine state directly. |
| [zum](../../../zum/src/zumd_daemon_admin.cc) | `AdminQuery::encodeCursor_` | Serializes the next cursor when more rows remain. |
| [ztcp](../../../ztcp/src/Ztcp.hh) | `Hub::hasPendingCxn_` | Boolean query of the pending count during shutdown. |
| [ztls](../../../ztls/src/ZtlsAge.cc) | `encode_`, `decode_` | File-local routines shared by identity and recipient operations. |
| [zquic](../../../zquic/src/ZquicCrypto.cc) | `CryptoStream::matches_` | Compares existing bytes in both payload paths. |
| [zhttp](../../../zhttp/src/ZhttpHPack.cc) | `HPackTxTable::dropOldest_` | Direct eviction in two capacity loops. |
| [zws](../../../zws/src/ZwsCodec.hh) | `Codec::peerClose_` | Handles an incoming close frame directly. |
| [zrest](../../../zrest/src/ZrestInput.hh) | `Input::fits_` | Common length check for three input forms. |
| [zjrpc](../../../zjrpc/src/ZjrpcIO.hh) | `BufOutput::reserve_` | Reserves space in the output buffer from two write paths. |
| [zmcp](../../../zmcp/src/Zmcp.hh) | `Peer::unsupported_` | Static response routine shared by several dispatch cases. |
| [zfix](../../../zfix/src/ZfixSBE.hh) | `StreamFrame::adjusted_` | Static result adjustment for two parsing paths. |
| [zrl](../../../zrl/src/ZrlTerminal.cc) | `Terminal::clrErase_` | Erase alternative alongside `clrOver` in `clr`. |
| [zgtk](../../../zgtk/src/ZGtkTreeModel.hh) | `TreeArray::cmp_` | Builds the comparator for sorting and insertion. The field comparator belongs to a different object. |
| [zdash](../../../zdash/src/zdash.cc) | `snapshotMatches_` | Template counting matching heap and hash samples. Also review the test driver's `formatAllocs_`. |

## Reasons to retain suffixes

- [zpkt](../../../zpkt/src/Zpkt.cc) implements the [ZmEngine](../../../zm/src/ZmEngine.hh)
  hooks `start_` and `stop_` through DeviceEngine and the Nif backends.
- [zpb](../../../zpb/src/Zpb.hh) uses the overload set `IsBuilder_` to
  define the alias `IsBuilder`. The bare name is taken. The same applies in zfb.
- [zdb_pq](../../../zdb_pq/src/ZdbPQ.cc) registers the free libpq callback
  `notice_`, which forwards to `Store::notice`. The suffix disambiguates
  lookup in the member context.
- [zdbus](../../../zdbus/src/ZdbusClient.cc) uses `uint32_t serial = serial_()`.
  A mechanical rename would shadow the member at both call sites.
- [ztls](../../../ztls/src/Ztls.hh) calls `clearPackets_` inside a Tx handoff.
  [zrl](../../../zrl/src/ZrlEditor.cc) uses double underscores to avoid C library names.

## Verification

The initial Clang ASan build stopped at an unresolved `ZfSchemaT` in
`ZfStruct.hh` before running the gRPC suites. The initial zverify run
reported member alignment issues and container warnings. No further build
or test run was requested.
