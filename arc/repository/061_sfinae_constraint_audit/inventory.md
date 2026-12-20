# Authored SFINAE defaults

The inventory scans tracked repository C and C++ files, including tests,
examples, and benchmarks. Historical archive and evidence paths are excluded.
Each entry is a candidate based on authored syntax. The inventory does not
establish overload equivalence or count macro expansions.

The scan examined 1,667 files. It found 401 candidates in 77 files.
The other 12 unnamed alias defaults use reflection or detection types.
Named type defaults are outside the inventory.

| Source | Count | Lines |
|---|---:|---|
| [zdash/src/zdash.cc](../../../zdash/src/zdash.cc#L697) | 1 | 697 |
| [zdb/src/Zdb.hh](../../../zdb/src/Zdb.hh#L2711) | 1 | 2711 |
| [zdb/src/ZdbMemStore.hh](../../../zdb/src/ZdbMemStore.hh#L115) | 1 | 115 |
| [zdb_pq/src/ZdbPQ.hh](../../../zdb_pq/src/ZdbPQ.hh#L608) | 3 | 608, 773, 933 |
| [zdf/src/ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh#L693) | 4 | 693, 768, 795, 893 |
| [zdf/src/ZdfStats.hh](../../../zdf_db/src/ZdfDBStats.hh#L140) | 1 | 140 |
| [ze/src/ZePlatform.hh](../../../ze/src/ZePlatform.hh#L249) | 2 | 249, 257 |
| [zf/src/ZfStruct.hh](../../../zf/src/ZfStruct.hh#L660) | 4 | 660, 707, 758, 801 |
| [zfb/src/Zfb.hh](../../../zfb/src/Zfb.hh#L1869) | 7 | 1869, 1880, 1887, 1894, 1896, 2717, 2758 |
| [zfix/src/ZfixFmt.hh](../../../zfix/src/ZfixFmt.hh#L250) | 1 | 250 |
| [zgrpc/src/ZgrpcCall.hh](../../../zgrpc/src/ZgrpcCall.hh#L138) | 6 | 138, 154, 161, 171, 185, 199 |
| [zgrpc/src/ZgrpcMulti.hh](../../../zgrpc/src/ZgrpcMulti.hh#L135) | 2 | 135, 138 |
| [zgtk/src/ZGtkTreeModel.hh](../../../zgtk/src/ZGtkTreeModel.hh#L772) | 1 | 772 |
| [zhttp/src/ZhttpClientImpl.hh](../../../zhttp/src/ZhttpClientImpl.hh#L4499) | 2 | 4499, 4504 |
| [zhttp/src/ZhttpCompression.hh](../../../zhttp/src/ZhttpCompression.hh#L95) | 4 | 95, 137, 144, 150 |
| [zhttp/src/ZhttpCore.hh](../../../zhttp/src/ZhttpCore.hh#L308) | 3 | 308, 361, 364 |
| [zhttp/src/ZhttpH1.hh](../../../zhttp/src/ZhttpH1.hh#L666) | 4 | 666, 728, 840, 845 |
| [zhttp/src/ZhttpH2Hub.hh](../../../zhttp/src/ZhttpH2Hub.hh#L363) | 5 | 363, 469, 479, 484, 489 |
| [zhttp/src/ZhttpH3.hh](../../../zhttp/src/ZhttpH3.hh#L1332) | 5 | 1332, 1481, 1491, 1501, 1511 |
| [zhttp/src/ZhttpNative.hh](../../../zhttp/src/ZhttpNative.hh#L322) | 20 | 322, 343, 448 (class template), 779, 783, 785, 814, 832, 843, 847, 867, 876, 898, 919, 936, 938, 952, 973, 991, 1095 (class template) |
| [zhttp/src/ZhttpWire.hh](../../../zhttp/src/ZhttpWire.hh#L372) | 1 | 372 |
| [zi/src/ZiFileTxStream.hh](../../../zi/src/ZiFileTxStream.hh#L93) | 4 | 93, 98, 135, 141 |
| [zi/src/ZiIOBuf.hh](../../../zi/src/ZiIOBuf.hh#L337) | 4 | 337, 342, 366, 372 |
| [zi/src/ZiIP.hh](../../../zi/src/ZiIP.hh#L84) | 2 | 84, 266 |
| [zi/src/ZiLog.hh](../../../zi/src/ZiLog.hh#L373) | 1 | 373 |
| [zi/src/ZiRingParams.hh](../../../zi/src/ZiRingParams.hh#L43) | 3 | 43, 63, 97 |
| [zi/src/ZiTxStream.hh](../../../zi/src/ZiTxStream.hh#L204) | 4 | 204, 209, 254, 260 |
| [zjrpc/src/ZjrpcIO.hh](../../../zjrpc/src/ZjrpcIO.hh#L95) | 7 | 95, 101, 116, 224, 230, 245, 288 |
| [zm/bench/zmlhbench.cc](../../../zm/bench/zmlhbench.cc#L60) | 2 | 60, 64 |
| [zm/src/ZmBitmap.hh](../../../zm/src/ZmBitmap.hh#L153) | 3 | 153, 159, 279 |
| [zm/src/ZmCache.hh](../../../zm/src/ZmCache.hh#L224) | 7 | 224, 229, 312, 374, 379, 386, 391 |
| [zm/src/ZmContext.hh](../../../zm/src/ZmContext.hh#L95) | 1 | 95 |
| [zm/src/ZmFn_.hh](../../../zm/src/ZmFn_.hh#L347) | 8 | 347, 352, 356, 361, 402, 406, 412, 418 |
| [zm/src/ZmHash.hh](../../../zm/src/ZmHash.hh#L705) | 9 | 705, 707, 827, 844, 857, 874, 941, 966, 987 |
| [zm/src/ZmLHash.hh](../../../zm/src/ZmLHash.hh#L841) | 7 | 841, 854, 871, 888, 1003, 1023, 1040 |
| [zm/src/ZmList.hh](../../../zm/src/ZmList.hh#L401) | 9 | 401, 414, 423, 436, 461, 480, 500, 543, 545 |
| [zm/src/ZmPQueue.hh](../../../zm/src/ZmPQueue.hh#L967) | 2 | 967, 2331 |
| [zm/src/ZmPolyCache.hh](../../../zm/src/ZmPolyCache.hh#L195) | 4 | 195, 200, 309, 367 |
| [zm/src/ZmRBTree.hh](../../../zm/src/ZmRBTree.hh#L544) | 12 | 544, 546, 621, 711, 730, 745, 764, 794, 825, 851, 1313, 1329 |
| [zm/src/ZmRef.hh](../../../zm/src/ZmRef.hh#L97) | 7 | 97, 197, 207, 216, 222, 236, 249 |
| [zm/src/ZmRing.hh](../../../zm/src/ZmRing.hh#L130) | 19 | 130, 159, 627, 821, 825, 829, 833, 849, 856, 985, 1001, 1014, 1032, 1053, 1081, 1091, 1121, 1365, 1395 |
| [zm/src/ZmScheduler.hh](../../../zm/src/ZmScheduler.hh#L488) | 1 | 488 |
| [zm/src/ZmScratch.hh](../../../zm/src/ZmScratch.hh#L263) | 8 | 263, 267, 278, 283, 381, 393, 419, 447 |
| [zm/test/ZmLHTest.cc](../../../zm/test/ZmLHTest.cc#L61) | 2 | 61, 66 |
| [zpb/src/Zpb.hh](../../../zpb/src/Zpb.hh#L1818) | 1 | 1818 |
| [zpkt/xdp/ZpktRing.hh](../../../zpkt/xdp/ZpktRing.hh#L172) | 2 | 172, 194 |
| [zt/src/ZtArray.hh](../../../zt/src/ZtArray.hh#L520) | 33 | 520, 555, 569, 604, 613, 617, 649, 681, 696, 736, 742, 1015, 1019, 1029, 1038, 1047, 1056, 1212, 1215, 1228, 1236, 1245, 1326, 1335, 1371, 1386, 1500, 1651, 1657, 1677, 1682, 1693, 1707 |
| [zt/src/ZtIconv.hh](../../../zt/src/ZtIconv.hh#L67) | 1 | 67 |
| [zt/src/ZtString.hh](../../../zt/src/ZtString.hh#L318) | 29 | 318, 339, 368, 392, 408, 438, 463, 489, 512, 521, 928, 937, 950, 959, 968, 977, 992, 996, 1022, 1038, 1051, 1115, 1124, 1154, 1201, 1358, 1368, 1426, 1431 |
| [zu/src/ZuArray.hh](../../../zu/src/ZuArray.hh#L536) | 8 | 536, 539, 549, 554, 722, 734, 770, 802 |
| [zu/src/ZuBox.hh](../../../zu/src/ZuBox.hh#L432) | 9 | 432, 435, 440, 478, 481, 519, 526, 536, 542 |
| [zu/src/ZuByteSwap.hh](../../../zu/src/ZuByteSwap.hh#L151) | 3 | 151, 164, 176 |
| [zu/src/ZuCmp.hh](../../../zu/src/ZuCmp.hh#L562) | 12 | 562, 571, 580, 597, 603, 609, 620, 629, 638, 656, 662, 668 |
| [zu/src/ZuDateTime.hh](../../../zu/src/ZuDateTime.hh#L395) | 10 | 395, 412, 414, 439, 1017, 1083, 1114, 1118, 1122, 1126 |
| [zu/src/ZuDecimal.hh](../../../zu/src/ZuDecimal.hh#L444) | 3 | 444, 454, 464 |
| [zu/src/ZuDecimalFn.hh](../../../zu/src/ZuDecimalFn.hh#L73) | 1 | 73 |
| [zu/src/ZuDerive.hh](../../../zu/src/ZuDerive.hh#L49) | 2 | 49, 54 |
| [zu/src/ZuFixed.hh](https://github.com/kaldron-labs/z/blob/f2f418fefa506c1309209f1faadd295d908ac3ab/zu/src/ZuFixed.hh#L133) | 3 | 133, 136, 139 |
| [zu/src/ZuHash.hh](../../../zu/src/ZuHash.hh#L193) | 4 | 193, 263, 326, 362 |
| [zu/src/ZuLib.hh](../../../zu/src/ZuLib.hh#L357) | 1 | 357 |
| [zu/src/ZuMArray.hh](../../../zu/src/ZuMArray.hh#L51) | 4 | 51, 133, 140, 146 |
| [zu/src/ZuPrint.hh](../../../zu/src/ZuPrint.hh#L89) | 3 | 89, 134, 138 |
| [zu/src/ZuPtr.hh](../../../zu/src/ZuPtr.hh#L85) | 6 | 85, 91, 100, 106, 117, 123 |
| [zu/src/ZuRef.hh](../../../zu/src/ZuRef.hh#L105) | 6 | 105, 111, 120, 126, 138, 147 |
| [zu/src/ZuSearch.hh](../../../zu/src/ZuSearch.hh#L50) | 2 | 50, 122 |
| [zu/src/ZuSemVer.hh](../../../zu/src/ZuSemVer.hh#L32) | 2 | 32, 34 |
| [zu/src/ZuSpan.hh](../../../zu/src/ZuSpan.hh#L266) | 14 | 266, 533, 538, 544, 562, 566, 687, 716, 725, 752, 761, 778, 797, 909 |
| [zu/src/ZuStream.hh](../../../zu/src/ZuStream.hh#L133) | 4 | 133, 150, 173, 195 |
| [zu/src/ZuString.hh](../../../zu/src/ZuString.hh#L90) | 2 | 90, 93 |
| [zu/src/ZuTime.hh](../../../zu/src/ZuTime.hh#L64) | 8 | 64, 207, 224, 240, 257, 297, 307, 317 |
| [zu/src/ZuTraits.hh](../../../zu/src/ZuTraits.hh#L307) | 6 | 307, 569, 576, 580, 596, 611 |
| [zu/src/ZuTuple.hh](../../../zu/src/ZuTuple.hh#L315) | 5 | 315, 404, 414, 604, 610 |
| [zu/src/ZuUnion.hh](../../../zu/src/ZuUnion.hh#L569) | 2 | 569, 572 |
| [zu/src/ZuVArray.hh](../../../zu/src/ZuVArray.hh#L47) | 3 | 47, 145, 149 |
| [zu/src/ZuVStream.hh](../../../zu/src/ZuVStream.hh#L121) | 3 | 121, 142, 165 |
| [zu/src/Zu_ntoa.hh](../../../zu/src/Zu_ntoa.hh#L245) | 4 | 245, 262, 407, 424 |
| [zutcp/src/ZutcpCliCxn.hh](../../../zutcp/src/ZutcpCliCxn.hh#L102) | 1 | 102 |
