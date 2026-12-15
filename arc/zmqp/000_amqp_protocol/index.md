# AMQP protocol brainstorm

## Agreed constraints

The proposed `zmqp` module depends on `zi`. The application chooses the
wire version when constructing each `Zmqp::Hub`. All endpoints on that Hub
use the selected version throughout its lifetime, including on reconnect.
Version probing is outside scope.

| Implementation namespace | Wire protocol |
| --- | --- |
| `Zmqp::V0` | AMQP 0-9-1 |
| `Zmqp::V1` | AMQP 1.0 |

## Decided class model

The five classes are `Zmqp::Hub`, `Zmqp::Cxn`, `Zmqp::Session`,
`Zmqp::Pub`, and `Zmqp::Sub`.

| Association | Cardinality | Meaning |
| --- | --- | --- |
| Application → `Hub` | 1 to 1..N | The application owns its Hubs. |
| `Hub` → `Cxn` | 1 to 0..N | Each `Cxn` belongs to one Hub's workload, derives from `ZiConnection`, and encapsulates one socket. |
| `Cxn` → `Session` | 1 to 0..N | Each active session uses one connection. It maps to a V0 channel or a V1 session. |
| `Hub` → `Pub` | 1 to 0..N | The Hub owns each `Pub`, which represents one publication topic. |
| `Hub` → `Sub` | 1 to 0..N | The Hub owns each `Sub`, which holds its topic or filter directly. |
| `Session` → active `Sub` | 1 to 0..N | Each active `Sub` uses one session. |
| `Pub` ↔ `Session` | many to many | In direct fan-out, a `Pub` can send across several sessions, and a session can carry traffic from several `Pub` objects. |

For direct fan-out, each `Pub` keeps a watch list of matching subscriptions.
A watch identifies a delivery path by channel and consumer tag on V0, or
by sender link on V1. Cancellation or detach removes the affected watch.

On V0, a consumer reads a queue whose bindings determine which routing keys
reach it. On V1, a receiver link identifies a source. Both versions allow
publishing and consuming on one connection.
[RabbitMQ messaging model](https://www.rabbitmq.com/tutorials/amqp-concepts) ·
[AMQP 1.0 transport](https://docs.oasis-open.org/amqp/core/v1.0/os/amqp-core-transport-v1.0-os.html)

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

- Closing a `Session` removes its entries from every `Pub` watch list and
  closes every `Sub` running on that session.
- Closing a `Cxn` implicitly closes every `Session` on that connection.
  Its former publishers continue serving their other sessions. Connection
  close can complete independently of a publisher drain.
- Closing a `Pub` stops admission of new publications and drains its
  outstanding publishing work. Close completes after that drain.
- Closing a `Hub` stops admission of new work and closes all its `Pub`
  objects. Only after every publisher drain completes does the Hub close
  all its connections. Existing sessions remain available for work needed
  to finish the publisher drains.

Back-pointers from shorter-lived objects to their owners are raw pointers.
During connection teardown, prevent new work on the closing paths, cancel
their timers, drain Rx and then Tx before releasing state referenced by
queued callbacks. These steps protect connection and session lifetimes.
The lifetime owner of an accepted `Cxn` and the application-visible outcome
of a publish whose peer confirmation is lost remain open. See the
[I/O teardown rules](../../../docs/io.md#teardown).

## Live publication and application recovery

The application's live publish targets every connected subscriber whose
subscription matches. The publisher keeps no backlog for absent subscribers.
The requested recovery behavior is for a joining subscriber to collect live
updates while receiving a snapshot. If the snapshot includes updates through
sequence S, the subscriber installs it, discards buffered updates through S,
then applies the later updates in order before continuing live.

The dependent application owns sequence assignment, snapshot contents,
requests and replies, buffering, and the transition to live processing.
The application assigns one sequence number per logical update on the
publisher's topic before fan-out. Every recipient of that update sees
the same sequence, including when recipients use different sessions.
Both versions of the Zmqp API must let the application implement this on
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
For live topic fan-out, each independent subscriber can consume its own
exclusive queue bound to the topic exchange. Consumers sharing one ordinary
queue compete for deliveries. A queue that outlives a consumer can retain
messages during its absence. V1 uses the same RabbitMQ routing entities
through AMQP addresses. The direct Hub-to-Hub watch list models the
live fan-out case. A publishing client connected to RabbitMQ has no direct
view of the broker's consumers or their sockets. Targeted replies through
the broker need a reply destination.
[RabbitMQ publish/subscribe](https://www.rabbitmq.com/tutorials/tutorial-three-java) ·
[RabbitMQ consumers](https://www.rabbitmq.com/docs/consumers) ·
[RabbitMQ V1 addresses](https://www.rabbitmq.com/docs/amqp#addresses)

For reliable publishing, V0 supports the RabbitMQ publisher-confirm extension.
If a connection fails before the confirm arrives, the peer may already
have accepted the publish. Retrying an unconfirmed publish on a new channel
can create a duplicate. [RabbitMQ reliability guide](https://www.rabbitmq.com/docs/reliability#data-safety-on-the-publisher-side)

On V1 reconnect, the endpoint establishes a new session and attaches a fresh
AMQP link. RabbitMQ omits link and delivery resumption, so a retry of an
unresolved transfer starts a new delivery and can also create a duplicate.
The common publish contract must allow this ambiguity.
[RabbitMQ AMQP 1.0 limitations](https://www.rabbitmq.com/docs/amqp#limitations)
