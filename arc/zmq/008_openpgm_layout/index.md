# 008 · OpenPGM source layout and licensing

The [zmq_pgm module](../../../zmq_pgm/README.md) is a C++ fork of OpenPGM
5.3.128 under LGPL-2.1-or-later. Its [source map](../../../zmq_pgm/PROVENANCE.md)
links the canonical revision and records the additional IPv4 header notices.
The [module build](../../../zmq_pgm/src/CMakeLists.txt) compiles the port and
Hub adapter in one directory. The independent peer still uses the pinned
upstream checkout.

Verified the 36 moved translation units, 49 headers and configuration
template against their previous contents after accounting for local include
paths. The module's five unit tests passed with socket access in the
existing `build/mq-provider` configuration. A staged `mq_pgm` install
contained the shared module, README, source map and both license files.
The license files matched the pinned upstream copies byte for byte.
