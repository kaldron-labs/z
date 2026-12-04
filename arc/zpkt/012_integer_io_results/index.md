# Integer I/O results

The [packet interface](../../../zpkt/src/Zpkt.hh) and its backend implementations
use `int` for scalar transmit status. The [TCP adapter](../../../zutcp/src/Zutcp.hh),
its transmit-resume callbacks, and the test implementations use the same type.
The [interface contract](../../../zpkt/INTERFACE.md) describes the `Zi::OK`,
`Zi::NotReady`, and `Zi::IOError` results. Batch transmit still returns an
unsigned accepted-prefix count.

The debug build compiled all five backends and both modules' integration
targets. All 35 debug unit tests, 31 AddressSanitizer unit tests, and four
AF_PACKET and DPDK integration tests passed.
