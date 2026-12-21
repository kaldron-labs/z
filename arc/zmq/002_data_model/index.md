# Messaging data model

The `zmq` module has four backends: `zmq_kafka`, `zmq_amqp`, `zmq_pgm`,
and `zmq_aeron`. This proposal defines their common application view.
The application publishes a named feed,
selects updates by topic or filter, and can recover from a snapshot. Each
transport supplies its own addressing, delivery outcomes, and recovery
positions. The starting point is the [adopted Zmq class model](../000_amqp_protocol/index.md#decided-class-model)
and the [Kafka discovery](../001_kafka/discovery.md).

## Decided Hub initialization and message buffers

The application selects a backend in `HubCf` and passes its workload
multiplexer to `Zmq::Hub::init`. The declaration follows
[`Zdb_::DB::init`](../../../zdb/src/Zdb.hh).

```cpp
void init(
  HubCf config,
  ZiMultiplex *mx,
  HubHandler handler,
  ZmRef<Protocol> protocol = {});
```

If the caller supplies a `Protocol`, the Hub initializes that instance.
Otherwise the Hub loads the configured backend module and resolves its
factory. Each backend exports the same entry point, following the
[`zdb` store factory convention](../../../zdb/src/ZdbStore.hh).

```cpp
#define ZmqProtocolFnSym "ZmqProtocol"
extern "C" Zmq::Protocol *ZmqProtocol();
```

`ZMQ_MODULE` is the canonical environment variable for selecting the
backend module by path. Applications that select a module from the
environment follow the [`ZDB_MODULE` example](../../../zdb/bench/zdbrepairbench.hh).

Every published or received message uses `ZiIOBuf`. All such buffers
come from the multiplexer passed to `init`. The selected `Protocol`
determines which concrete allocator types its transport requires and
obtains their handles from that multiplexer. The Hub retains the handles
and exposes access to them so an application can allocate a message for
publication without choosing a TCP, UDP, or multicast allocator itself.

The initial `zmq_pgm` backend may copy an outgoing payload from a
`ZiIOBuf` into OpenPGM and an incoming payload from OpenPGM into a
multiplexer-allocated `ZiIOBuf` for delivery to subscribers. OpenPGM
may allocate its own internal storage dynamically and perform its own
network I/O by calling OS socket APIs directly.

Register the required allocators while the multiplexer is stopped, after
attaching any multiplexer plugin and before the first buffer allocation.
For Zi-managed endpoints, bind the registered receive allocator on setup, including
reconnects. The application keeps the multiplexer alive through Hub
teardown and until the last dependent buffer is released. See the
[Zi allocator registration rules](../../../docs/io.md#allocator-registration).

### OpenPGM execution threads

Each `Zmq::Hub` using `zmq_pgm` owns its `Zmq::Protocol` instance.
The backend configuration names two dedicated worker threads on the
application-supplied `ZiMultiplex` for that instance. Rx owns receive
processing and Tx owns transmit processing. During initialization the
backend resolves each name with `mx->sid()`, following the
[Zdb store thread configuration](../../../zdb_pq/src/ZdbPQ.cc).
Initialization fails if either name resolves to an invalid scheduler ID,
if both resolve to the same thread, or if either selects the multiplexer's
reserved Rx or Tx thread.

The Hub keeps the protocol instance alive through shutdown. After the
Hub's publisher drain, the backend stops admitting new work, quiesces its
timers and socket activity, and drains queued work asynchronously on Rx
and then Tx before the Hub releases the instance. See the
[I/O teardown rules](../../../docs/io.md).

## Application contract

| Concept | Meaning |
| --- | --- |
| Feed | The named data set for which the application defines ordering and snapshots. A feed may have several independently ordered parts. |
| Update | Feed identity, logical routing key, payload, and any application sequence needed for recovery. Transport metadata travels alongside the update. |
| `Pub` | Publishes an update independently of downstream interest. Send completion describes the attempted publication. |
| `Sub` | Selects a feed and filter. Each active matching local `Sub` gets the update. Two identical filters create two local recipients. |
| `seqNo` | An application sequence number comparable within its declared feed or feed part and generation. The producer defines when it advances. |
| Position | A backend-specific coordinate, scoped to a particular source. A replay-capable source can issue a **resume position** identifying where to start the next read. |

Keep the logical key independent of the wire address. For example, a Hub
can receive one price feed and dispatch `prices.IBM` to both a `prices.*`
subscriber and an IBM-only subscriber. Configure the upstream route to
cover the local filters. A backend may do part of the filtering if the
result preserves this delivery contract. Creating another local `Sub`
need not open another socket, create a broker queue, or join another group.

## Backend mapping

| Backend | Address and source of order | How independent readers receive the feed | Position and recovery |
| --- | --- | --- | --- |
| Kafka | A topic has one or more partitions. Each record belongs to one partition. Its key can select a partition shared by many keys. | Standard consumer groups read independently. Within a group, assignment divides partitions among its members. One reader may fan out locally. | A topic-partition offset orders records and supports seeking within retention. Offsets may have gaps. A group checkpoint stores the next read position per partition. |
| RabbitMQ ordinary queues, V0/V1 | For topic routing, an exchange and routing key select bound queues. Each queue holds its own deliveries. | Independent queues can each receive the publication. Consumers on one ordinary queue compete. A receiving program can use one queue and dispatch to many local subscribers. | V0 delivery tags identify deliveries on a channel. V1 delivery tags and dispositions track delivery attempts on a link. Acknowledgment, settlement and redelivery give no arbitrary seek to an earlier record. |
| RabbitMQ Streams | An individual stream is a retained log. A super stream groups partition streams. Use the individual partition stream as the ordering scope. | Readers can consume the same retained data independently. | A stream offset locates a record within that stream's retained history. This requires RabbitMQ stream support and its offset conventions. |
| OpenPGM | Receivers join a multicast group. A transport session identifier (TSI) distinguishes a sender's sequence space, including when several senders use the same group. | The transport multicasts data and repairs losses within its transmit window. Receiving applications select messages locally. | PGM sequences **data packets** per TSI. A fragmented application message spans several packets. An unrecoverable gap requires application recovery. |
| Aeron | A subscription selects a channel and stream ID. Each publication session appears to the subscriber as an image with its own order. | Multiple subscribers can receive a publication. A subscriber can receive multiple images, including from distinct publishing sessions. | A position measures bytes in an image. Live retransmission repairs gaps. Aeron Archive can replay a recording from a valid position identified by recording ID and byte position. |

The mappings follow the [Kafka consumer API](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/consumer/KafkaConsumer.html),
[RabbitMQ routing](https://www.rabbitmq.com/tutorials/tutorial-five-java),
[RabbitMQ acknowledgments](https://www.rabbitmq.com/docs/confirms),
[AMQP 1.0 delivery state](https://docs.oasis-open.org/amqp/core/v1.0/os/amqp-core-transport-v1.0-os.html),
[RabbitMQ streams](https://www.rabbitmq.com/docs/streams),
[PGM transport and fragmentation](https://www.rfc-editor.org/rfc/rfc3208.html),
[Aeron transport](https://github.com/aeron-io/aeron/wiki/Transport-Protocol-Specification),
[Aeron Archive](https://github.com/aeron-io/aeron/wiki/Aeron-Archive).

## When two concepts can share an API

**Kafka partition and RabbitMQ queue.** Both are named or addressable inputs
from which a consumer receives records. That equivalence is sufficient for
an operation such as opening an input. For independent replay, the closer
mapping is Kafka topic → RabbitMQ super stream and Kafka partition →
individual partition stream. For work sharing, Kafka assigns a partition
to one member of a standard group at a time. An ordinary RabbitMQ queue
can distribute successive messages to different active consumers. Thus a
queue name alone cannot promise either a replay cursor or partition ownership.

**Kafka offset and application sequence.** An offset can serve as a
`seqNo` when the application explicitly chooses one partition as its
sequence domain and accepts broker-assigned, possibly sparse numbering.
The offset becomes known after append. If the publishing application must
stamp each update before sending it, or preserve its sequence across
transports, carry the application's `seqNo` in the update. Preserve the
Kafka offset separately for replay. The same rule applies to a RabbitMQ
stream offset. Keep PGM packet numbers, AMQP delivery tags, and Aeron byte
positions in their native units and scopes.

## Snapshot and restart

Suppose the application snapshot includes price update 120. Live-only
receivers activate the feed before the publisher takes the snapshot,
buffer updates, install the snapshot, discard buffered updates through
120, and apply the rest in order. The feed generation identifies a
sequence reset. A filtered subscriber may legitimately see 120 followed
by 123 if the intervening updates were for other securities.

For a replayable source, save the snapshot with the resume position for
each ordered input it covers. A snapshot covering Kafka offsets through
120 in partition 0 and 75 in partition 1 resumes at 121 and 76 respectively.
For an Aeron recording, save the byte position at the end of the last
included message. Let the backend provide resume positions to shared code
so the application never adds one to a byte position. If history has
expired, repeat snapshot recovery.

## Shared API and backend responsibilities

| Operation | Observable contract |
| --- | --- |
| Publish an update | Return the outcome at the requested assurance level. A backend must expose which levels it supports. Preserve Zmq's `NotSent` and `Unknown` distinction for confirmed sends. |
| Receive an update | Deliver the logical key and payload to each matching local subscriber. Expose the application sequence when supplied and the native position when meaningful. |
| Resume an input | Accept a position issued for that input and generation. Report unavailable history if the requested position is outside retention. |
| Close a subscriber | Remove that local recipient. Other subscribers with the same filter continue receiving. |

The shared operations are publish, subscribe, receive, observe interruption,
and close. Enable seeking or checkpointing only for an input with retained
history. Keep delivery acknowledgments scoped to their native delivery and
consumer commits scoped to their group and partition. Report what a send
completion actually establishes, such as local acceptance or broker
confirmation. PGM repair and Aeron transport progress cannot establish that
every downstream application processed an update.

`Hub` can own application handles on every backend. `Cxn` and `Session`
retain their decided V0/V1 meanings within `zmq_amqp`. A Kafka rebalance, a PGM
sender session, and an Aeron image have distinct lifetimes. Model their
appearance or loss through backend events where the application needs
them. The AMQP close cascade and its publisher-drain deadline apply to
`zmq_amqp`. This cross-product mapping is a proposal for dependent-facing APIs.
