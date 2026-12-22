# OpenPGM provenance

The canonical origin of this C++ fork is [OpenPGM](https://github.com/steve-o/openpgm).
The repository pins [release 5.3.128](https://github.com/steve-o/openpgm/tree/cd3456a5c437bb542d9af2a37778ec7941dc05a5/openpgm/pgm)
at `cd3456a5c437bb542d9af2a37778ec7941dc05a5` in `zmq_pgm/ext/openpgm`.
See the upstream [license notice](LICENSE) and [LGPL text](COPYING).

Paths in the first column are relative to upstream `openpgm/pgm`.
The second column names files in `zmq_pgm/src` or describes their replacements.
The source files retain their copyright notices. The Galois table uses
upstream data with C++ linkage.
The version translation unit was generated with
`SOURCE_DATE_EPOCH=1598843649`. The module builds both inputs directly.

The port carries the checksum, header and option initialization changes from
`ext/openpgm.patch` and its Linux `DISABLE_REUSEPORT` setting. The module
contains the C++ packet, window, repair and platform code. The interoperability
peer builds separately from canonical OpenPGM.

The packet parse and timer declarations from `include/impl/packet_parse.h`
and `include/impl/timer.h` moved to their owning types. The old byte-order,
compiler and integer compatibility headers were replaced by Zu and standard
C++ declarations. The old list, queue, hash, allocation wrappers for message
strings, clock and synchronization sources have been replaced by Zm, Zt
and typed owner records. The table covers the sources still built.

| Upstream input | Z source |
| --- | --- |
| `cpu.c` | `ZmqPGMCPU.cc` |
| `mem.c` | `ZmqPGMMem.cc` |
| `messages.c` | `ZmqPGMMessages.cc` |
| `error.c` | `ZmqPGMError.cc` |
| `packet_parse.c` | `ZmqPGMPacketParse.cc` |
| `packet_test.c` | `ZmqPGMPacketTest.cc` |
| `sockaddr.c` | `ZmqPGMSockaddr.cc` |
| `if.c` | `ZmqPGMIF.cc` |
| `inet_lnaof.c` | `ZmqPGMInetLnaOf.cc` |
| `getifaddrs.c` | `ZmqPGMGetIfAddrs.cc` |
| `getnetbyname.c` | `ZmqPGMGetNetByName.cc` |
| `getnodeaddr.c` | `ZmqPGMGetNodeAddr.cc` |
| `getprotobyname.c` | Removed. Zi opens the IANA PGM protocol number. |
| `indextoaddr.c` | `ZmqPGMIndexToAddr.cc` |
| `indextoname.c` | `ZmqPGMIndexToName.cc` |
| `nametoindex.c` | `ZmqPGMNameToIndex.cc` |
| `inet_network.c` | `ZmqPGMInetNetwork.cc` |
| `md5.c` | `ZmqPGMMD5.cc` |
| `gsi.c` | `ZmqPGMGSI.cc` |
| `tsi.c` | `ZmqPGMTSI.cc` |
| `txw.c` | `ZmqPGMTxWindow.cc` |
| `rxw.c` | `ZmqPGMRxWindow.cc` |
| `skbuff.c` | `ZmqPGMPacketBuf.cc` |
| `socket.c` | `ZmqPGMSocket.cc` |
| `source.c` | `ZmqPGMSource.cc` |
| `receiver.c` | `ZmqPGMReceiver.cc` |
| `recv.c` | `ZmqPGMRecv.cc` |
| `engine.c` | `ZmqPGMEngine.cc` |
| `timer.c` | `ZmqPGMTimer.cc` |
| `net.c` | `ZmqPGMNet.cc` |
| `rate_control.c` | `ZmqPGMRateControl.cc` |
| `checksum.c` | `ZmqPGMChecksum.cc` |
| `reed_solomon.c` | `ZmqPGMReedSolomon.cc` |
| `galois_tables.c` | `ZmqPGMGaloisTables.cc` |
| `wsastrerror.c` | `ZmqPGMWsaError.cc` |
| `histogram.c` | `ZmqPGMHistogram.cc` |
| `version_generator.py → version.c` | `ZmqPGMVersion.cc` |
| `include/impl/checksum.h` | `ZmqPGMChecksum_.hh` |
| `include/impl/cpu.h` | `ZmqPGMCPU_.hh` |
| `include/impl/engine.h` | Removed. Zi owns receive sockets. |
| `include/impl/errno.h` | `ZmqPGMErrno_.hh` |
| `include/impl/fixed.h` | `ZmqPGMFixed_.hh` |
| `include/impl/framework.h` | `ZmqPGMFramework_.hh` |
| `include/impl/galois.h` | `ZmqPGMGalois_.hh` |
| `include/impl/getifaddrs.h` | `ZmqPGMGetIfAddrs_.hh` |
| `include/impl/getnetbyname.h` | `ZmqPGMGetNetByName_.hh` |
| `include/impl/getnodeaddr.h` | `ZmqPGMGetNodeAddr_.hh` |
| `include/impl/getprotobyname.h` | Removed with its implementation. |
| `include/impl/histogram.h` | `ZmqPGMHistogram_.hh` |
| `include/impl/i18n.h` | `ZmqPGMI18n_.hh` |
| `include/impl/indextoaddr.h` | `ZmqPGMIndexToAddr_.hh` |
| `include/impl/indextoname.h` | `ZmqPGMIndexToName_.hh` |
| `include/impl/inet_lnaof.h` | `ZmqPGMInetLnaOf_.hh` |
| `include/impl/inet_network.h` | `ZmqPGMInetNetwork_.hh` |
| `include/impl/ip.h` | `ZmqPGMIP_.hh` |
| `include/impl/md5.h` | `ZmqPGMMD5_.hh` |
| `include/impl/mem.h` | `ZmqPGMMem_.hh` |
| `include/impl/messages.h` | `ZmqPGMMessages_.hh` |
| `include/impl/nametoindex.h` | `ZmqPGMNameToIndex_.hh` |
| `include/impl/net.h` | `ZmqPGMNet_.hh` |
| `include/impl/notify.h` | Removed. Zi schedules I/O and timers. |
| `include/impl/packet_test.h` | `ZmqPGMPacketTest_.hh` |
| `include/impl/processor.h` | `ZmqPGMProcessor_.hh` |
| `include/impl/rate_control.h` | `ZmqPGMRateControl_.hh` |
| `include/impl/receiver.h` | `ZmqPGMReceiver_.hh` |
| `include/impl/reed_solomon.h` | `ZmqPGMReedSolomon_.hh` |
| `include/impl/rxw.h` | `ZmqPGMRxWindow_.hh` |
| `include/impl/security.h` | `ZmqPGMSecurity_.hh` |
| `include/impl/sn.h` | `ZmqPGMSeq_.hh` |
| `include/impl/sockaddr.h` | `ZmqPGMSockaddr_.hh` |
| `include/impl/socket.h` | `ZmqPGMSocket_.hh` |
| `include/impl/source.h` | `ZmqPGMSource_.hh` |
| `include/impl/sqn_list.h` | `ZmqPGMSeqList_.hh` |
| `include/impl/txw.h` | `ZmqPGMTxWindow_.hh` |
| `include/impl/wsastrerror.h` | `ZmqPGMWsaError_.hh` |
| `include/pgm/engine.h` | `ZmqPGMEngine.hh` |
| `include/pgm/error.h` | `ZmqPGMError.hh` |
| `include/pgm/gsi.h` | `ZmqPGMGSI.hh` |
| `include/pgm/if.h` | `ZmqPGMIF.hh` |
| `include/pgm/in.h` | `ZmqPGMNetTypes.hh` |
| `include/pgm/mem.h` | `ZmqPGMMem.hh` |
| `include/pgm/messages.h` | Removed. Diagnostics use Zi logging. |
| `include/pgm/msgv.h` | `ZmqPGMMsgVec.hh` |
| `include/pgm/packet.h` | `ZmqPGMPacket.hh` |
| `include/pgm/pgm.h` | Removed. The Hub loads the private backend factory. |
| `include/pgm/skbuff.h` | `ZmqPGMPacketBuf.hh` |
| `include/pgm/socket.h` | `ZmqPGMSocket.hh` |
| `include/pgm/time.h` | `ZmqPGMTime.hh` |
| `include/pgm/tsi.h` | `ZmqPGMTSI.hh` |
| `include/pgm/types.h` | `ZmqPGMTypes.hh` |
| `include/pgm/version.h` | `ZmqPGMVersion.hh` |
| CMake-generated `config.h` | CMake generates `ZmqPGMConfig.hh` from `ZmqPGMConfig.hh.in`. |

## Additional notices for `ZmqPGMIP_.hh`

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
