# 011 · PGM network parsing

Deleted the OpenPGM index-to-name, index-to-address, network and host
portion helpers. The [interface parser](../../../zi/src/ZiIf.cc)
uses ZiIP for literals and hostnames, ZiIf for native device names and
ZuTokenizer and Zu_atou for CIDR and IPv6 zones. An explicit prefix
selects a subnet. A bare network address uses the interface mask.
The [connection](../../../zmq_pgm/src/ZmqPGMCxn.cc) takes the selected
address directly and rejects a family mismatch.

The six Linux [unit cases](../../../zmq_pgm/test/ZmqPGMTest.cc) passed
with the default interface, a device name, its IPv4 address and its CIDR
selector. Invalid configuration coverage includes out-of-range IPv4 and
IPv6 prefixes, a zone on IPv4 and mismatched group and source families.
Live IPv6 multicast and interoperability with the independent peer were
not exercised.
