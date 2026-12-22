# OpenPGM provenance

The canonical origin of this C++ fork is [OpenPGM](https://github.com/steve-o/openpgm).
The repository pins [release 5.3.128](https://github.com/steve-o/openpgm/tree/cd3456a5c437bb542d9af2a37778ec7941dc05a5/openpgm/pgm)
at `cd3456a5c437bb542d9af2a37778ec7941dc05a5` in `zmq_pgm/ext/openpgm`.
See the upstream [license notice](LICENSE) and [LGPL text](COPYING).

Paths in the first column are relative to upstream `openpgm/pgm`.
The second column names files in `zmq_pgm/src` or describes their replacements.
The source files retain their copyright notices. The Galois table uses
upstream data with C++ linkage.
The version translation unit retains the pinned release numbers.

The port carries the checksum, header and option initialization changes from
`ext/openpgm.patch`. The module
contains the C++ packet, window, repair and platform code. The interoperability
peer builds separately from canonical OpenPGM.

The packet parse and timer declarations from `include/impl/packet_parse.h`
and `include/impl/timer.h` moved to their owning types. The old byte-order,
compiler and integer compatibility headers were replaced by Zu and standard
C++ declarations. Zm, Zt and typed owner records replace the upstream
containers, clock and synchronization code.

On Linux, `ZiIf::mreq` selects the local interface and multicast groups
at startup. Zi owns the interface lookup and host resolution. The PGM
connection passes the resulting `ZiMReq` to `ZiMultiplex`. The Rx and Tx
windows keep protocol metadata alongside references to Zi I/O buffers.

The table covers the sources still built.

| Upstream input | Z source |
| --- | --- |
| `error.c` | `ZmqPGMError.cc` |
| `packet_parse.c` | `ZmqPGMPacketParse.cc` |
| `if.c` | `ZiIf::mreq` |
| `getifaddrs.c` | `ZiIf::mreq` |
| `getnodeaddr.c` | `ZiIf::mreq` |
| `getprotobyname.c` | Removed. Zi opens the IANA PGM protocol number. |
| `md5.c` | `ZmqPGMMD5.cc` |
| `gsi.c` | `ZmqPGMGSI.cc` |
| `tsi.c` | `ZmqPGMTSI.cc` |
| `txw.c` | `ZmqPGMTxWindow.cc` |
| `rxw.c` | `ZmqPGMRxWindow.cc` |
| `skbuff.c` | Zi owns packet storage. The windows retain protocol state directly. |
| `socket.c` | `ZmqPGMCxn.cc` |
| `source.c` | `ZmqPGMSource.cc` |
| `receiver.c` | `ZmqPGMRx.cc` |
| `recv.c` | `ZmqPGMRecv.cc` |
| `timer.c` | `ZmqPGMTimer.cc` handles protocol deadlines on Rx. `ZmScheduler` schedules wakeups. |
| `rand.c` | Workers use the thread-local generator through `ZmRand`. |
| `net.c` | `ZmqPGMNet.cc` |
| `rate_control.c` | `ZmqPGMRateControl.cc` |
| `checksum.c` | `ZmqPGMChecksum.cc` |
| `reed_solomon.c` | `ZmqPGMReedSolomon.cc` |
| `galois_tables.c` | `ZmqPGMGaloisTables.cc` |
| `histogram.c` | `ZmqPGMHistogram.cc` |
| `version_generator.py → version.c` | `ZmqPGMVersion.cc` |
| `include/impl/checksum.h` | `ZmqPGMChecksum.hh` |
| `include/impl/engine.h` | `Zmq::Protocol` reserves the workers. Zi owns the endpoints. |
| `include/impl/fixed.h` | `ZmqPGMFixed.hh` |
| `include/impl/framework.h` | Each source includes its own dependencies. |
| `include/impl/galois.h` | `ZmqPGMGalois.hh` |
| `include/impl/getifaddrs.h` | `ZiIf::mreq` |
| `include/impl/getnodeaddr.h` | `ZiIf::mreq` |
| `include/impl/getprotobyname.h` | Removed with its implementation. |
| `include/impl/histogram.h` | `ZmqPGMHistogram.hh` |
| `include/impl/i18n.h` | Removed the translation layer. Diagnostics use Ze exceptions and Zi logging. |
| `include/impl/ip.h` | `ZmqPGMIP.hh` |
| `include/impl/md5.h` | `ZmqPGMMD5.hh` |
| `include/impl/notify.h` | Removed. Zi schedules I/O and timers. |
| `include/impl/rate_control.h` | `ZmqPGMRateControl.hh` |
| `include/impl/receiver.h` | `ZmqPGMRx.hh` |
| `include/impl/reed_solomon.h` | `ZmqPGMReedSolomon.hh` |
| `include/impl/rxw.h` | `ZmqPGMRxWindow.hh` |
| `include/impl/socket.h` | `ZmqPGMCxn.hh` |
| `include/impl/source.h` | `ZmqPGMCxn.hh` declares `TxCounter` alongside the connection statistics. |
| `include/impl/sqn_list.h` | `ZmqPGMSeqList.hh` |
| `include/impl/txw.h` | `ZmqPGMTxWindow.hh` |
| `include/pgm/error.h` | `ZmqPGMError.hh` |
| `include/pgm/gsi.h` | `ZmqPGMGSI.hh` |
| `include/pgm/if.h` | Removed the standalone interface diagnostics. |
| `include/pgm/in.h` | Zi multicast requests and endpoint options. |
| `include/pgm/messages.h` | Removed. Diagnostics use Zi logging. |
| `include/pgm/msgv.h` | `ZmqPGMMsgVec.hh` |
| `include/pgm/packet.h` | `ZmqPGMPacket.hh` |
| `include/pgm/pgm.h` | Removed. The Hub loads the private backend factory. |
| `include/pgm/skbuff.h` | `ZmqPGMPacketState.hh` |
| `include/pgm/socket.h` | `ZmqPGMCxn.hh` |
| `include/pgm/time.h` | `ZmqPGMTime.hh` |
| `include/pgm/tsi.h` | `ZmqPGMTSI.hh` |
| `include/pgm/types.h` | `ZmqPGMTypes.hh` |
| `include/pgm/version.h` | `ZmqPGMVersion.hh` |
| CMake-generated `config.h` | CMake passes detected capabilities as private compile definitions on `ZmqPGM`. |

## Additional notices for `ZmqPGMIP.hh`

```text
Copyright (c) 1982, 1986, 1993
     The Regents of the University of California.  All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.
4. Neither the name of the University nor the names of its contributors
   may be used to endorse or promote products derived from this software
   without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
SUCH DAMAGE.

Copyright (c) 1996-1999 by Internet Software Consortium.

Permission to use, copy, modify, and distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND INTERNET SOFTWARE CONSORTIUM DISCLAIMS
ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES
OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL INTERNET SOFTWARE
CONSORTIUM BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR
PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS
ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS
SOFTWARE.
```
