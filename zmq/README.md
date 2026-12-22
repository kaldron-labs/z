# Zmq messaging

## Local price example

Select `--example-modules mq` when configuring Z on Linux or Windows.
Build `zmq-examples` with CMake. From the build directory, run
[`bin/zmqsub`](example/zmqsub.cc) first, then [`bin/zmqpub`](example/zmqpub.cc)
in another terminal. On Windows use `bin\zmqsub.exe` and `bin\zmqpub.exe`.
The subscriber prints `prices.IBM 123.45` and both programs exit.

The [shared setup](example/prices.hh) uses UDP-encapsulated PGM on IPv4
loopback. CMake supplies the module path. The publisher includes the feed
and topic in the payload so the subscriber can route the message.

## Hub setup

Create one workload `ZiMultiplex` and configure dedicated, isolated Rx and
Tx workers for the Hub. Initialize the Hub while allocator registration is
open. Pass `HubCf`, the multiplexer, a `HubHandler`, and optionally an
injected `Protocol`. For dynamic loading, assign
`HubCf::module = getenv("ZMQ_MODULE")` and pass the backend configuration
as a borrowed `ZfCf::AnyNode` through `HubCf::protocolCf`. Keep the node
alive through `Hub::init()`. See the [OpenPGM backend](../zmq_pgm/README.md).

On the application's control thread, add feeds, add topics to each feed,
call `publish(feed)` for outgoing feeds, and register each local subscriber
with `subscribe(feed, topic, filter, owner)`. A null topic selects all of
the feed's topics that satisfy the optional filter. Registry and endpoint
registration is a setup operation. Start the multiplexer, then call
`Hub::start()` from the control thread. It returns after activation on Rx.
Check both startup results.

## Receive and recovery

Each complete frame is routed once. With no `FrameFn`, each incoming APDU
is a frame. A custom `FrameFn` follows the ZiRxStream contract. Return the
number of bytes consumed in the current span to complete a frame, zero to
continue to the next span, or a negative result to discard the partial
frame and report interruption. The callback must support rescanning
incomplete input. `maxFrame` and `maxSessions` bound partial frame storage.
`RouteFn` sets the message's feed and topic and may set the application
sequence. All active matching subscriptions receive the same frame on Rx.
Call `Sub::close()` to suppress later deliveries to that subscription.

Retain a `ZmRef<RxMsg>` to keep its exact frame bytes, including after the
subscription closes. Callbacks should treat the frame as read-only once
routed. Use the source token to distinguish senders. An application can
retain live messages in an `RxQueue` during snapshot acquisition, advance
its head to the first sequence after the snapshot, and apply later
contiguous updates. A gap discards an incomplete frame for the affected
source and notifies interested subscribers. Registry and endpoint
pointers may be dereferenced only while their Hub is alive. Release all
retained buffers before destroying the workload multiplexer.

## Publish and close

`Hub::send(feed, topic, completion)` returns a stream for an existing Pub.
Use `Hub::alloc()` for detached buffers. Rollover stages bytes and a
successful nonempty `flush()` admits one publication. Admission includes
pending handoffs to Tx and is bounded by `HubCf::capacity`. A false flush
rejects the batch synchronously. Destroying an unfinished stream or
overwriting it by move assignment discards staged bytes. The same
successful stream can publish again.

When the backend reports a positive maximum payload size, each flush uses
one buffer. A write or reservation that would require rollover fails the
stream and discards the unsent publication. A failed stream stays failed.
Create another stream to publish again. The backend's total byte limit
also applies.

Tx calls the completion once per admitted batch. `Accepted` means local
transport acceptance. `NotSent` means the batch was never submitted or the
transport could establish that it was unsent. `Unknown` means the transport
may have sent data. The application owns delivery tracking and recovery.

`Pub::close()` closes admission and drains pending work. `Hub::close(done)`
drains all Pubs with a default timeout of ten seconds per Pub, measured
from its close. Keep the Hub and multiplexer alive until the first close
callback. Complete producer calls and discard their streams before Hub
destruction. A repeated close does not register another callback.
