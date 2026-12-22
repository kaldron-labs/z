# 010 · PGM memory and interface lookup

Removed the OpenPGM memory wrappers and `PGM_DEBUG=gc-friendly` handling.
The [Linux interface list](../../../zi/src/ZiIf.cc) stays
with libc until `freeifaddrs`. Default address selection reads that list
directly. Reed–Solomon matrix scratch uses `ZmScratch`.

[ZiIf](../../../zi/src/ZiIf.hh) exposes native interface name lookup for
Linux and Windows. Zpkt and the PGM backend use it. The
[PGM configuration guide](../../../zmq_pgm/README.md#configuration)
describes interface selection and the move from network aliases to Zi
host resolution.

Linux builds of Zi, Zpkt and ZmqPGM passed. ZiPlatformTest passed and the
six PGM unit cases passed with both default and named interfaces. The five
changed Zpkt interoperability sources passed syntax checks. Cross-compiled
ZiIf and linked it against MinGW IP Helper. Clang also cross-compiled
ZiPlatformTest. Native Windows execution and hardware interoperability
remain unverified.
