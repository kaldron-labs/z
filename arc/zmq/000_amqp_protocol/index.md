# AMQP protocol brainstorm

## Agreed constraints

The `zmq_amqp` backend uses `zi`. The application chooses the AMQP
wire version in `HubCf` when initializing a `Zmq::Hub` for this backend. All endpoints on that Hub
use the selected version throughout its lifetime, including on reconnect.
Version probing is outside scope.

| Implementation namespace | Wire protocol |
| --- | --- |
| `Zmq::V0` | AMQP 0-9-1 |
| `Zmq::V1` | AMQP 1.0 |

## Decided class model

The five classes are `Zmq::Hub`, `Zmq::Cxn`, `Zmq::Session`,
`Zmq::Pub`, and `Zmq::Sub`.

| Association | Cardinality | Meaning |
| --- | --- | --- |
| Application → `Hub` | 1 to 1..N | The application owns its Hubs. |
| `Hub` → `Cxn` | 1 to 0..N | Each `Cxn` belongs to one Hub's workload and encapsulates one socket as a `ZiConnection` subclass. The listening Hub owns each accepted `Cxn` through final teardown. |
| `Cxn` → `Session` | 1 to 0..N | Each active session uses one connection. It maps to a V0 channel or a V1 session. |
| `Hub` → `Pub` | 1 to 0..N | The Hub owns each `Pub`, which represents one publication topic. |
| `Hub` → `Sub` | 1 to 0..N | The Hub owns each `Sub`, which holds its topic or filter directly. |
| `Session` → active `Sub` | 1 to 0..N | Each active `Sub` uses one session. |
| `Pub` ↔ `Session` | many to many | A publication can travel over several sessions, and a session can carry publications from several `Pub` objects. |

A `Pub` publishes each feed update regardless of subscriber count or
interest in the security. For example, an exchange publishes both IBM and
AAPL price changes even when nobody subscribes to AAPL. A downstream
program receiving the feed matches each update against its active filters
and dispatches it to every matching `Sub`.
Two `Sub` objects with the same filter remain independent recipients, even
on the same session. How the application dispatches one recipient's updates
to worker threads is an application decision.

The application creates a `Sub` with a topic or filter. This fully specifies
its routing interest. Queue identity and binding operations belong to the
protocol implementation wherever a peer requires them.

On a direct connection, the AMQP delivery path carries the feed to the
receiving program. That program maintains the local subscription interest.
Adding or removing a local `Sub` changes which callbacks receive an update.

## Listening and lifetime

A Hub can publish and subscribe concurrently, perform either role alone,
or have no active role. It owns its listeners and accepts connections when
its endpoints require inbound traffic.

The proposed listener API follows `ZiMultiplex`. The application calls
`Hub::listen` to start accepting on a local endpoint and
`Hub::stopListening` to stop accepting there. Established connections
have their own lifetime. Zi supplies listen, failure and accept callbacks
and identifies the listener by local IP and port. Applications use Zi's
listener settings. The AMQP version is Hub-wide. V0 tunes channel and
frame limits per connection, and V1 peers exchange their limits in
`OPEN`. Keep those values on the `Cxn`. Use Zi's listener state directly
unless a specific protocol requirement calls for additional per-listener
state. Zi dispatches stop to Rx, so Hub teardown must drain
pending callbacks before releasing their owners.
[Zi listener API](../../../zi/src/ZiMultiplex.hh) ·
[Zi listener dispatch](../../../zi/src/ZiMultiplex.cc)

### Decided close semantics

- Closing a `Session` detaches its delivery paths from each affected `Pub` and
  closes every `Sub` running on that session.
- Closing a `Cxn` implicitly closes every `Session` on that connection.
  Its former publishers continue serving their other sessions. Connection
  close can complete independently of a publisher drain.
- Closing a `Pub` stops admission of new publications and drains its
  outstanding publishing work. The Hub configures one publisher drain
  timeout interval for all its publishers, defaulting to 10 seconds.
  Each `Pub` measures the interval from the start of its drain and finishes
  early if all attempts complete. At expiry it completes each remaining
  attempt once with `NotSent` if it can prove the message was never sent,
  or `Unknown` if the peer may have accepted it.
- Closing a `Hub` stops admission of new work and closes all its `Pub`
  objects. Only after every publisher drain completes does the Hub close
  all its connections. Existing sessions remain available for work needed
  to finish the publisher drains.

Back-pointers from shorter-lived objects to their owners are raw pointers.
During connection teardown, prevent new work on the closing paths, cancel
their timers, drain Rx and then Tx before releasing state referenced by
queued callbacks. These steps protect connection and session lifetimes.
See the [I/O teardown rules](../../../docs/io.md#teardown).

### Decided connection ownership and publish completion

**Accepted connection ownership.** The listening `Hub` retains each
accepted `Cxn` from acceptance through final teardown, including during
the handshake and while it has zero sessions. The `Cxn` points back to
the Hub with a raw pointer. Local close, handshake failure and peer
disconnect converge on one close operation. It retires the sessions and
their delivery paths, drains connection callbacks in Rx then Tx order, and releases
the Hub's owning reference once. Stopping the listener leaves already
accepted connections under the same owner.

**Lost confirmation.** For a send requesting peer confirmation, report
one terminal completion per attempted delivery. Report a known peer
outcome when available. If the connection closes before the message
could have been sent, report `NotSent`. If the peer might have accepted
it and its outcome remains unknown, report `Unknown`. Serialize outcome
processing and close on the owning thread so a racing confirmation and
disconnect complete the attempt only once. In direct fan-out, losing one
session affects only that delivery path. A broker confirmation applies
to the publication sent to that broker.

The application decides whether to retry an ambiguous send. It owns the
feed sequence and recovery policy.

## Live publication and application recovery

The publisher keeps no backlog for absent subscribers.
The requested recovery behavior is for a joining subscriber to collect live
updates while receiving a snapshot. If the snapshot includes updates through
sequence S, the subscriber installs it, discards buffered updates through S,
then applies the later updates in order before continuing live.

The dependent application owns sequence assignment, snapshot contents,
requests and replies, buffering, and the transition to live processing.
The application assigns one sequence number per logical update on the
publisher's topic before fan-out. Every recipient of that update sees
the same sequence, including when recipients use different sessions.
Both versions of the Zmq API must let the application implement this on
both ends. The subscriber needs to observe when its live subscription is
active and when it is interrupted, and retain received updates while a
snapshot is in progress. The publisher needs to send application-defined
data identifying the feed and sequence and continue live publication while
the application serves a recovering subscriber. In direct Hub-to-Hub
operation, the snapshot travels over the requesting subscriber's TCP
connection. The API must preserve enough context from the request to
send the response to that peer on the appropriate AMQP delivery path.

A proposed acceptance scenario runs the same dependent on V0 and V1.
Activate the live subscription before taking the snapshot. Publish updates
while the snapshot is in progress, including one already covered by its
boundary. Keep a second matching subscriber live throughout. Verify both
receive live updates, only the requester receives the snapshot, and the
recovering dependent applies each later matching update once.
Interrupt the subscription during catch-up and verify the dependent can
detect the interruption before declaring itself live.

Neither core wire version specifies a snapshot request, completion marker,
or cutover sequence for this procedure. V0 delivery tags identify deliveries
on one channel. V1 has optional message group and group-sequence properties,
but their presence does not establish a snapshot protocol. RabbitMQ stream
offsets provide replay of retained records. A snapshot of application state
uses the dependent's convention shared by the endpoints.
[V0 delivery tags](https://www.rabbitmq.com/docs/confirms#delivery-identifiers-delivery-tags) ·
[V1 message properties](https://docs.oasis-open.org/amqp/core/v1.0/os/amqp-core-messaging-v1.0-os.html) ·
[RabbitMQ streams](https://www.rabbitmq.com/docs/streams)

## RabbitMQ compatibility

RabbitMQ is the behavioral reference and the peer used in interoperability
integration tests for both versions. Production deployments can run without
RabbitMQ. The application selects the wire version for its AMQP peer.

When connected to RabbitMQ, a publisher sends one publication to the
broker. RabbitMQ routes it to matching queues using exchanges and bindings.
For example, a downstream program can consume the price feed from a queue
bound to `prices.*` and route updates to its local `Sub` objects. V1 uses
the same RabbitMQ routing entities through AMQP addresses. Targeted replies through
the broker need a reply destination.
[RabbitMQ publish/subscribe](https://www.rabbitmq.com/tutorials/tutorial-three-java) ·
[RabbitMQ consumers](https://www.rabbitmq.com/docs/consumers) ·
[RabbitMQ V1 addresses](https://www.rabbitmq.com/docs/amqp#addresses)

For both V0 and V1, exercise the same fan-out case directly and through
RabbitMQ. Activate A and B on one session with filter `prices.*`, then
publish `prices.IBM` and `prices.AAPL`. Verify A and B each receive both
updates. Close A, publish another matching update, and verify B receives it.
Keep the feed connection active, close B, and publish again. Verify the
feed still carries the update while the receiving program invokes zero
subscription callbacks.

For reliable publishing, V0 supports the RabbitMQ publisher-confirm extension.
If a connection fails before the confirm arrives, the peer may already
have accepted the publish. Retrying an unconfirmed publish on a new channel
can create a duplicate. [RabbitMQ reliability guide](https://www.rabbitmq.com/docs/reliability#data-safety-on-the-publisher-side)

On V1 reconnect, the endpoint establishes a new session and attaches a fresh
AMQP link. RabbitMQ omits link and delivery resumption, so a retry of an
unresolved transfer starts a new delivery and can also create a duplicate.
If acceptance remains uncertain, report `Unknown` to the application.
[RabbitMQ AMQP 1.0 limitations](https://www.rabbitmq.com/docs/amqp#limitations)
