# Kafka and the Zmq data model

A Kafka producer writes a record to a broker, which appends it to one
partition of a topic. Consumers fetch records independently while the
broker retains them. A Zmq `Pub` publishes its live feed independently of
subscriber interest. Receiving programs filter and dispatch updates. In Kafka, the producer can finish a
send while every consumer is offline. The roles of publishing and consuming
map across the two systems. Delivery paths and recovery positions differ.
[Kafka design](https://kafka.apache.org/43/design/design/) ·
[Decided Zmq model](../000_amqp_protocol/index.md#decided-class-model)

## Classes and cardinalities

| Class | Adopted AMQP relationship | Kafka counterpart |
| --- | --- | --- |
| `Hub` | The application owns one or more Hubs. Each selects V0 or V1 and owns its `Pub` and `Sub` objects. | An application can own a set of producer and consumer clients. The broker runs the cluster-side storage and delivery service. |
| `Cxn` | One socket belongs to one Hub's workload. A Hub can have many connections. | One client can maintain TCP connections to several brokers to reach different partitions. |
| `Session` | One connection carries zero or more V0 channels or V1 sessions. | There is no corresponding AMQP-style session. Kafka identifies the topic and partition in produce and fetch requests. A partition persists across connections. |
| `Pub` | One publication topic per `Pub`. Publishers and sessions have a many-to-many relationship through direct fan-out. | A producer can write many topics, and a topic can have many producers. Each record goes to one partition. Brokers serve the readers, so the producer needs no subscriber watch list. |
| `Sub` | One topic or filter per `Sub`. Each active `Sub` uses one session, which can carry several subscriptions. | One consumer can subscribe to several topics or a topic-name pattern. Its assignment can span several partitions and brokers and can change during the consumer's lifetime. |

The Kafka mappings describe the standard producer and consumer-group APIs.
[Kafka introduction](https://kafka.apache.org/43/getting-started/introduction/) ·
[Producer API](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/producer/KafkaProducer.html) ·
[Consumer API](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/consumer/KafkaConsumer.html)

## What a subscription to IBM prices means

With an AMQP topic exchange, `prices.IBM` can be a routing key matched by a
binding such as `prices.*`. Kafka permits the whole string `prices.IBM` as
a topic name. Another layout uses topic `prices` and record key `IBM`.
With standard keyed partitioning and a fixed partition count, updates with
the same serialized key go to the same numbered partition. Other symbols
can share it. Subscribing to `prices` reads records from assigned partitions.
Selecting only IBM then requires filtering by key. A Kafka topic-name
pattern selects topics and has no effect on record keys.
[RabbitMQ topic routing](https://www.rabbitmq.com/tutorials/tutorial-five-java) ·
[Kafka producer configuration](https://kafka.apache.org/43/configuration/producer-configs/) ·
[Kafka consumer API](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/consumer/KafkaConsumer.html)

A client contacts a bootstrap broker to discover cluster and partition
metadata. In the Java API, `partitionsFor("prices")` lists the topic's
partitions. With `subscribe`, polling joins the group, and `assignment()`
reports the partitions this consumer currently reads. Rebalance callbacks
report changes. Applications can also select partitions explicitly with
`assign`. In a standard group, each assigned partition has one consumer
at a time. Two independent applications that both need the full feed can
use distinct group IDs and track progress separately.
[Kafka design](https://kafka.apache.org/43/design/design/) ·
[Kafka consumer API](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/consumer/KafkaConsumer.html)

## Snapshot and catch-up

Zmq leaves sequence assignment and snapshots to the dependent application.
The subscriber receives live updates while installing a snapshot through
sequence S, drops buffered updates covered by S, and applies later updates.
[Zmq recovery contract](../000_amqp_protocol/index.md#live-publication-and-application-recovery)

Kafka provides an ordered log and a seek position per partition. Suppose a
snapshot includes all updates through offset 120 in partition 0 and offset
75 in partition 1. After installing it, the consumer can seek to 121 and
76 respectively and fetch the remaining retained records. Two partitions
can both contain offset 120. A snapshot spanning partitions therefore needs
a consistent mapping from its application state to the next offset in each
partition. The application supplies that mapping and handles a checkpoint
older than the retained data. A committed consumer offset records a restart
position for the group. An AMQP delivery acknowledgment concerns an
individual delivery or range of deliveries.
[Kafka consumer offsets and seek](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/consumer/KafkaConsumer.html) ·
[RabbitMQ acknowledgments](https://www.rabbitmq.com/docs/confirms)

## Close behavior and the application API

Closing a Zmq `Session` detaches its delivery paths and closes its active `Sub`
objects. Closing a `Cxn` closes its sessions. Closing a `Hub` drains every
`Pub` before closing connections. In Kafka, a consumer can reconnect after
a broker socket fails and continue fetching. Explicit consumer close ends
its participation. Kafka producer flush waits for previously submitted
sends to complete under the configured acknowledgment policy. If several
topic-specific publication handles share a Kafka producer, its flush covers
pending sends across those topics.
[Zmq close semantics](../000_amqp_protocol/index.md#decided-close-semantics) ·
[Kafka producer API](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/producer/KafkaProducer.html) ·
[Kafka consumer API](https://kafka.apache.org/41/javadoc/org/apache/kafka/clients/consumer/KafkaConsumer.html)

**Implication for the shared API.** Payloads, application metadata,
asynchronous publish completion and delivery callbacks are candidates for
sharing. A dependent that relies on routing, replay or draining needs to
know what a destination selects, what position it can resume from, and
which pending sends a close covers. The `zmq_kafka` backend supplies
Kafka-specific behavior under the [shared data model](../002_data_model/index.md).
