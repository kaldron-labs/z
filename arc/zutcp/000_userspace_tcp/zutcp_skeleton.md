# Zutcp allocation sequence

```cpp
ZiMultiplex mx{ZiMxParams{}.rxThread(1).txThread(2).scheduler([](auto &s) {
  s.nThreads(3).thread(3, [](auto &t) { t.isolated(true); });
})};

auto xdp = Zpkt::instance(Zpkt::Type::Xdp);
Zpkt::Params xdpParams{Zpkt::Xdp::Params{.ifindex = ifindex, .txSid = 3}};
auto opened = xdp->init(&mx, xdpParams);
if (opened.is<ZeException>()) {
  ZiLogEvent(ZuMv(opened.p<ZeException>()));
  return 1;
}

ZmRef<Zutcp::Instance> tcp = new Zutcp::Instance{};
auto initialized = tcp->init(&mx, ZuMv(xdp), tcpParams);
if (initialized.is<ZeException>()) {
  ZiLogEvent(ZuMv(initialized.p<ZeException>()));
  return 1;
}
mx.plugin(ZuMv(tcp));

// Protocol initialization runs here. Inside its init, the protocol retains:
// m_socketRxAllocator = mx->allocator<Zi::IOBufType::Rx, RxBuf, RxSize>(rxCount);
auto txUDP = mx.allocator<Zi::IOBufType::TxUDP>(udpTxCount);
auto tx0 = mx.allocator<Zi::IOBufType::TxTCP>(txCount0);
auto tx1 = mx.allocator<Zi::IOBufType::TxTCP>(txCount1);

if (needTxBuffersBeforeStart) {
  auto allocated = mx.alloc();
  if (allocated.is<ZeException>()) {
    ZiLogEvent(ZuMv(allocated.p<ZeException>()));
    return 1;
  }
  // The application can now allocate outgoing buffers from txUDP, tx0, and tx1.
}
if (!mx.start()) return 1;
```

Each protocol retains its typed network Rx allocator and passes it to `listen`, `connect`, or `udp`. In plugin mode the allocator returns a stub and the plugin attaches packet backing on delivery. In kernel mode it returns a buffer with built-in storage.

The first network Rx request records the common plugin ingress pool. Each native Tx request adds its distinct pool to the Tx pool list. Explicit or implicit `mx.alloc()` closes allocator registration and calls `plugin->alloc(rxPool, txPools)`. Zutcp forwards those pools to XDP. After a failed allocation, later attempts use the same pool set.

Close endpoints and drain their callbacks before stopping the multiplexer.
Return retained packet buffers before destroying it. The multiplexer finalizes
the registered Zutcp instance while its allocators live. Zutcp finalizes XDP,
which closes the registration and releases the arena and device resources.
