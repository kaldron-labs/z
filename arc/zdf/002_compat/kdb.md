# kdb+

Deliver a typed q IPC endpoint for one trade table. Choose the first read from the customer’s q transcript. A named function has a bounded argument and result contract. A qSQL string requires evaluation, and a tickerplant subscriber requires live updates. [KX IPC guide](https://code.kx.com/q/basics/ipc/) · [qSQL queries](https://code.kx.com/q/basics/qsql/)

## Delivery milestones

1. Implement q IPC handshake, framing and typed insert on an unkeyed table. Map q symbols to ZdfDB keyed strings and retain q temporal units and null representations. Compare the row indices returned by synchronous insert.
2. Serve the site’s named read or the bounded qSQL example below. Verify typed empty results and ordering after reopen. For a tickerplant subscriber, use ZdfDB follow for replay-to-live handoff, then implement the site’s subscription calls, filters and update messages.
3. Import historical partitions through source q, resolve each enumerated symbol, and record the tickerplant log position at the snapshot. Resume there and verify the first live update across reconnect and end-of-day rollover before cutting subscribers over.

## Customer interfaces and migration

- **Feed.** Producers may insert synchronously or send asynchronous typed `.u.upd` messages to a tickerplant. Match the site's table schemas, function names, ordering and end-of-day behavior. [q IPC](https://code.kx.com/q/basics/ipc/) · [Tickerplant](https://code.kx.com/q/architecture/tickq/)
- **Query.** A q IPC client can pull a typed table by sending q text or invoking a named function with typed arguments. A tickerplant client can instead call `.u.sub` with a table and symbols and receive subsequent `upd` messages. Match subscription replacement, symbol filtering and the site's reconnect/replay procedure. Kdb Insights customers may also use its structured `POST /data` retrieval API. That is an additional product-specific contract. [Subscription API](https://code.kx.com/q/architecture/uq/) · [Insights getData](https://code.kx.com/insights/1.21/api/database/query/get-data.html)
- **Migration.** Read historical partitions through the source q process and send bounded typed table batches into Zdf. Resolve enumerated symbols against the source symbol dictionary. Record the live tickerplant log and message position corresponding to the snapshot, then replay the remainder before handing consumers over. Verify q types, nulls, nanosecond timestamps, counts per symbol and the first update after reconnect. [Partitioned databases](https://code.kx.com/q/database/) · [Symbol files](https://code.kx.com/q/wp/symfiles/) · [Tick logging](https://code.kx.com/q/architecture/tickq/)

## First client workflow

Use a single kdb+ 4.x process as the reference, with an unkeyed `trade` table containing timestamp, symbol, float and long columns. The following q client sends a synchronous insert and two reads. The last trade arrives late. On an initially empty table the insert returns row indices 0 and 1, the first query returns both trades in insertion order, and the final query returns only the late trade. The query strings define the projection and predicates the prototype must evaluate. [q insert and return values](https://code.kx.com/q/ref/insert/) · [qSQL queries](https://code.kx.com/q/basics/qsql/)

```q
/ On the reference server
trade:([]ts:`timestamp$();sym:`symbol$();px:`float$();sz:`long$())

/ On the client, with either server listening on port 5010
h:hopen `:localhost:5010
batch:(2025.01.02D10:00:02.000000000 2025.01.02D10:00:01.000000000;`IBM`IBM;101.5 100.5;10 20j)
h (`insert;`trade;batch)
h "select ts,sym,px,sz from trade where sym=`IBM"
h "select ts,px from trade where sym=`IBM,ts<2025.01.02D10:00:02.000000000"
```

## What Z supplies and what the server needs

- **IPC session.** Use Ztcp for the listener, receive buffers and replies. Implement the q credentials/capability handshake and eight-byte message header, including endianness, message kind, compression flag and length. Decode a synchronous call containing a mixed list and typed vectors, or a character vector containing query text. Encode a response containing row indices, a q table, or a q error. Preserve column names, order and vector types even for zero rows. KX clients can compress larger messages on remote connections. A loopback demonstration alone cannot establish compatibility with a remote feed. [Ztcp server lifecycle](../../../ztcp/README.md) · [IPC handshake and compression](https://code.kx.com/q/basics/ipc/#protocol) · [KX serialization examples](https://code.kx.com/q/kb/serialization/)
- **Storage and time.** Use a fixed Zdf frame with a locally generated primary write time. Keep the q timestamp as a separate signed nanosecond value relative to 2000-01-01, price as a double, size as a signed integer, and the symbol as a keyed String backed by the built-in per-column dictionary. Resolve symbol labels across tables and sessions. Reconstruct the q types on reply, including typed nulls where supported. Record validity separately wherever a q value collides with a Zdf sentinel. The late trade takes the next offset. Scan visible offsets and apply predicates to the supplied trade timestamp. A secondary index on symbol and trade time can accelerate narrow historical queries. [q types and nulls](https://code.kx.com/q/basics/datatypes/) · [Zdf codec limits](../../../zdf_db/README.md#field-and-codec-mapping) · [Write-time assignment](../../../zdf_db/README.md#timestamp-columns)
- **Visibility and replay.** A synchronous insert must expose its rows to the next query on that connection. Publish complete batches, preserving the symbol mapping and visible row count across reopen. An unkeyed q table accepts duplicate rows. Replaying an insert after losing the response can append a second copy. An asynchronous q send receives no response, so a feed using that mode also needs ordered processing before a subsequent synchronous read. [q IPC message kinds](https://code.kx.com/q/basics/ipc/) · [Insert semantics](https://code.kx.com/q/ref/insert/) · [Zdf row writes](../../../zdf_db/README.md#writing-rows)

## Tickerplant and interactive q clients

For a tickerplant feed, capture the actual application calls first. The KX tick scripts implement feed updates, symbol-filtered subscriptions, publication, logging and end-of-day handling. A listener serving the trade table above covers a different client workflow. Zdf's historical reads and live follow can support a subscriber, but the server still needs the expected update messages and a consistent replay position. For an interactive q client, the cost instead comes from expression evaluation, dictionaries and keyed tables, vector operations, grouping and as-of joins. Zdf column projection is only the scan beneath those operations. [KX tickerplant](https://github.com/KxSystems/kdb-tick/blob/master/tick.q) · [Subscription functions](https://github.com/KxSystems/kdb-tick/blob/master/tick/u.q) · [As-of join semantics](https://code.kx.com/q/ref/aj/) · [Zdf read and follow](../../../zdf_db/README.md#reading-rows-and-columns)

## Client acceptance checks

Run the same q client against both servers. Compare the insert result, exact table values and `meta` on the returned tables, including an empty result. Include repeated symbols, equal timestamps, a typed null and a repeated insert. Reopen persistent storage and repeat the reads. For remote deployments, send a compressible batch over a non-loopback connection and verify that the peer actually used compression. Passing these checks would support the fixed-table IPC claim. Tickerplant and interactive q workloads need their own client transcripts. [KX IPC guide](https://code.kx.com/q/basics/ipc/) · [Shared verification criteria](research.md)
