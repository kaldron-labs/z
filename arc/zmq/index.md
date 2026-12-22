# zmq

`zmq` is Z's messaging module. Its application-facing data model spans
four backends. Development starts with `zmq_pgm`, using the OpenPGM library
for reliable multicast transport.

| Backend | Protocol or transport |
| --- | --- |
| `zmq_kafka` | Apache Kafka |
| `zmq_amqp` | AMQP 0-9-1 and AMQP 1.0, with RabbitMQ as the interoperability target |
| `zmq_pgm` | Pragmatic General Multicast (OpenPGM) |
| `zmq_aeron` | Aeron Transport |

## Design phases

- [000 · AMQP protocol brainstorm](000_amqp_protocol/index.md) · 2026-12-11
  · [Decided class model](000_amqp_protocol/index.md#decided-class-model)
- [001 · Kafka discovery](001_kafka/index.md) · 2026-12-11
- [002 · Messaging data model](002_data_model/index.md) · 2026-12-21
  · [Decided Hub initialization and message buffers](002_data_model/index.md#decided-hub-initialization-and-message-buffers)
- [003 · Initial OpenPGM implementation plan](003_initial_pgm/index.md) · 2026-12-21
- [004 · OpenPGM integration](004_zmq_pgm/index.md) · 2026-12-21
- [005 · Hub module path](005_hub_module_path/index.md) · 2026-12-22
- [006 · Hub drain interval](006_drain_interval/index.md) · 2026-12-22
- [007 · Hub cache-line alignment](007_hub_alignment/index.md) · 2026-12-22
- [008 · OpenPGM source layout and licensing](008_openpgm_layout/index.md) · 2026-12-22
- [009 · OpenPGM build configuration](009_pgm_build_config/index.md) · 2026-12-22
- [010 · PGM memory and interface lookup](010_pgm_interface_lookup/index.md) · 2026-12-22
- [011 · PGM network parsing](011_pgm_network_parsing/index.md) · 2026-12-22
- [012 · PGM checksum prefetch removal](012_pgm_prefetch/index.md) · 2026-12-22
- [013 · PGM connection and packet storage](013_pgm_zi_integration/index.md) · 2026-12-22
- [014 · PGM cleanup transcripts](014_pgm_cleanup/index.md) · 2026-12-22
- [015 · Local price examples and Windows support](015_prices_examples/index.md) · 2026-12-22
