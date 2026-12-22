# Local price examples and Windows support

The [publisher](../../../zmq/example/zmqpub.cc) and
[subscriber](../../../zmq/example/zmqsub.cc) exchange one `prices.IBM`
quote using UDP-encapsulated PGM on loopback. The
[shared setup](../../../zmq/example/prices.hh) owns the worker pair and
drains the hub before stopping the multiplexer.
[Build and run instructions](../../../zmq/README.md#local-price-example)

Windows builds use [Zi adapter enumeration](../../../zi/src/ZiIf.cc),
compiler feature guards for checksums and 64-bit intermediates in fixed-point
arithmetic. The PGM tests retain Linux-specific provider failure cases on Linux.

Linux delivered `prices.IBM 123.45` locally without interface setup.
Windows checks covered component selection and cross-compilation to objects.
Native linking and execution remain unverified.
