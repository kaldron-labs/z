# Shared built-in socket code in ZiMultiplex

These excerpts show the source behind the epoll and IOCP duplication estimate. Each section links to the working-tree source. Omission markers mark platform branches. Function signatures, comments, directives, blank lines and punctuation-only lines are excluded from the counts. Inline functions with a body on the signature line count once for the body. Debug logging and multiline statements count by physical line.

| Source group | Counted lines |
| --- | ---: |
| Direct fallback bodies | 101 |
| Helpers reached by the kernel fallbacks | 126 |
| Shutdown drain | 7 |
| Header types and storage | 49 |

The direct fallback sections begin after plugin dispatch. The shutdown excerpts show the old built-in drain. Each kernel plugin takes over that work and reports completion through pluginStopped(). The core waits once for the selected plugin. `debugBuf()` and `wildcard()` live in ZiMultiplex core and contribute zero duplicated lines. The plan inlines `ZiTOS(v)` at each `getTOS` call site and removes `tosValue()`. Both implementations of `tcpMPS()` are platform-specific, giving it zero shared body lines.

## Direct fallback bodies

### `udp_()`

[ZiMultiplex.cc lines 666–1015](zi/src/ZiMultiplex.cc#L666) · 14 counted lines

```cpp
  Socket s;

// … platform-specific source omitted …

  ZmRef<ZiConnection> cxn;

  cxn = fn(ZiCxnInfo {
      ZiCxnType::UDP, s, options,
      {localIP, localPort}, {remoteIP, remotePort},
      !!remoteIP ? udpMPS(s, ipType) : ~uint32_t(0), rxAllocator });

  if (!cxn) {
    Zi::closeSocket(s);
    return;
  }

  if (!cxnAdd(cxn, s)) return;

  cxn->connected();

  ZiDEBUG(this, ([socket = s, ip = remoteIP, port = remotePort](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
      << " UDP CONNECTED to " << ip << ':' << port;
  }));

}
```

### `connect_()`

[ZiMultiplex.cc lines 1073–1150](zi/src/ZiMultiplex.cc#L1073) · 15 counted lines

```cpp
  Socket s = ::socket(family(ipType), SOCK_STREAM, IPPROTO_TCP);
  if (Zi::nullSocket(s)) {
    ZeError e = ZeLastSockError;
    Error("socket", Zi::IOError, e);
    failFn(false);
    return;
  }

  if (!initSocket(s, options)) {
    Zi::closeSocket(s);
    failFn(false);
    return;
  }

  if (!!localIP || localPort) {
// … platform-specific source omitted …
  }

  ZiDEBUG(this, ([socket = s, ip = remoteIP, port = remotePort](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
      << " CONNECTING to " << ip << ':' << port;
  }));

  ZiSockAddr remote(remoteIP, remotePort);

// … platform-specific source omitted …
}
```

### `listen_()`

[ZiMultiplex.cc lines 1426–1599](zi/src/ZiMultiplex.cc#L1426) · 19 counted lines

```cpp

  Socket lsocket;
  ZiIPType::T ipType = !!localIP ? localIP.type() : ZiIPType::V4;
  if (!localIP) localIP = wildcard(ipType);

// … platform-specific source omitted …

  if (!localPort) {
    ZiSockAddr local;
    local.init(ipType);
// … platform-specific source omitted …
      Error("getsockname", Zi::IOError, e);
      failFn(false);
      return;
    }
    local.sync();
    localPort = local.port();
  }

  ZmRef<Listener> listener = new Listener(
      this, acceptFn, lsocket, nAccepts, localIP, localPort, options, rxAllocator);

// … platform-specific source omitted …

  if (!listenerAdd(listener, lsocket)) {
    Zi::closeSocket(lsocket);
    failFn(false);
    return;
  }

// … platform-specific source omitted …

  m_nAccepts += nAccepts;

  listenFn(listener->info());

// … platform-specific source omitted …
}
```

### `stopListening_()`

[ZiMultiplex.cc lines 1617–1642](zi/src/ZiMultiplex.cc#L1617) · 15 counted lines

```cpp
  Socket lsocket;
  unsigned nAccepts;

  {
    ListenerHash::CIter i(*m_listeners);
    ZmRef<Listener> listener;

    while (listener = i()) {
      if (localIP == listener->info().ip &&
	  localPort == listener->info().port) {
	lsocket = listener->info().socket;
	nAccepts = listener->info().nAccepts;
	goto found;
      }
    }
    return;
  }

found:
  listenerDel(lsocket);

  // under IOCP this will cause all pending accepts to complete with an error
  Zi::closeSocket(lsocket);

  m_nAccepts -= nAccepts;
}
```

### `watch()`

[ZiMultiplex.cc lines 2596–2600](zi/src/ZiMultiplex.cc#L2596) · 4 counted lines

```cpp
  ZmGuard<ZmRWLock> guard(m_cxnWatchLock);
  ZmAssert(!m_addCxnFn && !m_delCxnFn, return);
  m_addCxnFn = ZuMv(addCxnFn);
  m_delCxnFn = ZuMv(delCxnFn);
}
```

### `unwatch()`

[ZiMultiplex.cc lines 2605–2608](zi/src/ZiMultiplex.cc#L2605) · 3 counted lines

```cpp
  ZmGuard<ZmRWLock> guard(m_cxnWatchLock);
  m_addCxnFn = {};
  m_delCxnFn = {};
}
```

### `send()`

[ZiMultiplex.cc lines 2218–2414](zi/src/ZiMultiplex.cc#L2218) · 18 counted lines

```cpp
  unsigned n;

  auto buf = m_txContext.buf->data() + m_txContext.offset;
  unsigned len = m_txContext.buf->length - m_txContext.offset;
  ZeError e;

// … platform-specific source omitted …

#ifdef ZiMultiplex_FILTER
  if (ZuUnlikely(m_mx->filterTx(this, buf, len))) {
    n = len;
    goto executed;
  }
#endif

// … platform-specific source omitted …

#ifdef ZiMultiplex_FILTER
executed:
#endif
  executedSend(n);

  if (ZuLikely(m_txContext.completed())) {
    if (m_txContext.disconnected()) disconnect(false);
    return;
  }

  if (ZuLikely(m_txContext.offset >= m_txContext.buf->length)) {
    m_txContext.complete();
    return;
  }

  buf = m_txContext.buf->data() + m_txContext.offset;
  len = m_txContext.buf->length - m_txContext.offset;

// … platform-specific source omitted …

  goto retry;
}
```

### `disconnect_1()`

[ZiMultiplex.cc lines 2689–2699](zi/src/ZiMultiplex.cc#L2689) · 6 counted lines

```cpp
  if (!m_txUp.load_()) {
    m_mx->rxRun([cxn = ZmRef(this), peer]() {
      cxn->notifyDisconnected(peer);
    });
    return;
  }
  
  m_txUp = false;

  m_mx->rxRun([cxn = ZmRef(this), peer]() { cxn->disconnect_2(peer); });
}
```

### `close_1()`

[ZiMultiplex.cc lines 2831–2843](zi/src/ZiMultiplex.cc#L2831) · 7 counted lines

```cpp
  if (!m_txUp.load_()) {
    m_mx->rxRun([cxn = ZmRef(this), peer]() {
      cxn->notifyDisconnected(peer);
    });
    return;
  }
  
  m_txUp = false;

  m_txContext.complete();

  m_mx->rxRun([cxn = ZmRef(this), peer]() { cxn->close_2(peer); });
}
```

## Helpers reached by the kernel fallbacks

### `udpMPS()`

[ZiMultiplex.cc lines 57–70](zi/src/ZiMultiplex.cc#L57) · 6 counted lines

```cpp
static unsigned udpMPS(Zi::Socket s, int ipType)
{
  int mtu = 0;
// … platform-specific source omitted …
  bool v6 = ipType == ZiIPType::V6;
  if (getsockopt(s, v6 ? IPPROTO_IPV6 : IPPROTO_IP,
      v6 ? IPV6_MTU : IP_MTU, (char *)&mtu, &len)) return ~uint32_t(0);
  int overhead = v6 ? 48 : 28;
  return mtu > overhead ? unsigned(mtu - overhead) : ~uint32_t(0);
}
```

### `family()`

[ZiMultiplex.cc lines 433–441](zi/src/ZiMultiplex.cc#L433) · 5 counted lines

```cpp
static int family(ZiIPType::T type)
{
  switch (type) {
    case ZiIPType::V6:
      return AF_INET6;
    default:
      return AF_INET;
  }
}
```

### `txTOSType()`

[ZiMultiplex.cc lines 456–461](zi/src/ZiMultiplex.cc#L456) · 3 counted lines

```cpp
static ZiIPType::T txTOSType(const ZiSockAddr &addr, ZiIP local, ZiIP remote)
{
  ZiIP ip = addr ? addr.ip() : remote;
  if (!ip) ip = local;
  return ip.v4() || ip.mappedV4() ? ZiIPType::V4 : ZiIPType::V6;
}
```

### `executedConnect()`

[ZiMultiplex.cc lines 1260–1282](zi/src/ZiMultiplex.cc#L1260) · 14 counted lines

```cpp
void ZiMultiplex::executedConnect(ZiConnectFn fn, ZiCxnInfo &ci)
{
  ci.mps = tcpMPS(ci.socket);
  ZmRef<ZiConnection> cxn = fn(ci);

  if (!cxn) {
    Zi::closeSocket(ci.socket);
    return;
  }

  if (!cxnAdd(cxn, ci.socket)) return;

  cxn->connected();

  ZiDEBUG(this, ([
    socket = ci.socket,
    ip = ci.remote.ip(),
    port = ci.remote.port()
  ](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
      << " TCP CONNECTED to " << ip << ':' << port;
  }));
}
```

### `allCxns_()`

[ZiMultiplex.cc lines 1366–1383](zi/src/ZiMultiplex.cc#L1366) · 13 counted lines

```cpp
unsigned ZiMultiplex::allCxns_(Ztc::Mx::AllCxnsFn fn) const
{
  ZmRef<CxnHash> cxns = m_cxns;
  if (!cxns) return 0;
  unsigned n = cxns->count_();
  if (!n) return 0;
  using CxnRefs =
    ZtArray<ZmRef<ZiConnection>, ZtArrayHeapID<"Zi.CxnRefs">>;
  auto refs = ZmScratch(
    ZmRef<ZiConnection>, n, CxnRefs::VHeap);
  {
    auto i = cxns->citer();
    while (ZmRef<ZiConnection> cxn = i.val())
      refs.push(ZuMv(cxn));
  }
  refs.all([&fn](ZmRef<ZiConnection> &cxn) { fn(cxn.ptr()); });
  return refs.length();
}
```

### `connected()`

[ZiMultiplex.cc lines 1764–1777](zi/src/ZiMultiplex.cc#L1764) · 1 counted lines

```cpp
void ZiConnection::connected()
{
  connected(m_rxContext);

// … platform-specific source omitted …
}
```

### `recv()`

[ZiMultiplex.cc lines 1835–2073](zi/src/ZiMultiplex.cc#L1835) · 5 counted lines

```cpp
{
#ifdef ZiMultiplex_DEBUG
  if (m_mx->trace()) m_mx->traceCapture();
#endif

  if (ZuUnlikely(!m_rxUp.load_())) {
    m_rxContext.complete();
// … platform-specific source omitted …
  }

  if (ZuUnlikely(m_rxContext.completed()))
// … platform-specific source omitted …

  ZmAssert(m_rxContext.buf);

// … platform-specific source omitted …
}
```

### `errorRecv()`

[ZiMultiplex.cc lines 2125–2139](zi/src/ZiMultiplex.cc#L2125) · 7 counted lines

```cpp
void ZiConnection::errorRecv(int status, ZeError e)
{
  bool peer = status == Zi::IOError &&
    (e.errNo() == ZiENOTCONN || e.errNo() == ZiECONNRESET);
  if (m_rxUp.load_()) close(peer);
  if (status == Zi::IOError &&
      (e.errNo() == ZiENOTCONN || e.errNo() == ZiECONNRESET)) return;
  Error(
// … platform-specific source omitted …
      Zi::IOError, e);
}
```

### `executedRecv()`

[ZiMultiplex.cc lines 2141–2156](zi/src/ZiMultiplex.cc#L2141) · 8 counted lines

```cpp
void ZiConnection::executedRecv(unsigned n)
{
  ZiDEBUG(m_mx, "executedRecv()");

  ZmAssert(!m_rxContext.completed());

#ifdef ZiMultiplex_FILTER
  if (ZuUnlikely(m_mx->filterRx(
	  this, m_rxContext.buf->end(), n)))
    return;
#endif

  m_rxCalls++, m_rxBytes += n;
  m_rxContext.buf->length += n;
  while (!m_rxContext());
}
```

### `errorSend()`

[ZiMultiplex.cc lines 2416–2435](zi/src/ZiMultiplex.cc#L2416) · 12 counted lines

```cpp
void ZiConnection::errorSend(int status, ZeError e)
{
  m_txContext.length = -1;
  m_txContext();
  if (m_info.options.udp() && status == Zi::IOError &&
      (e.errNo() == ZiECONNREFUSED || e.errNo() == ZiECONNRESET))
    return;
  bool peer = status == Zi::IOError &&
    (e.errNo() == ZiENOTCONN || e.errNo() == ZiECONNRESET);
  close_1(peer);
  if (status == Zi::IOError &&
      (e.errNo() == ZiENOTCONN || e.errNo() == ZiECONNRESET)) return;
  Error(
// … platform-specific source omitted …
      status, e);
}
```

### `executedSend()`

[ZiMultiplex.cc lines 2437–2456](zi/src/ZiMultiplex.cc#L2437) · 4 counted lines

```cpp
void ZiConnection::executedSend(unsigned n)
{
  ZiDEBUG(m_mx, "executedSend()");

// … platform-specific source omitted …

  m_txCalls++, m_txBytes += n;

  m_txContext.length = n;
  // the completion may synchronously call send_() for the next message
  while (!m_txContext());
}
```

### `initSocket()`

[ZiMultiplex.cc lines 2458–2551](zi/src/ZiMultiplex.cc#L2458) · 1 counted lines

```cpp
bool ZiMultiplex::initSocket(Socket s, const ZiCxnOptions &options)
{
// … platform-specific source omitted …

  return true;
}
```

### `cxnAdd()`

[ZiMultiplex.cc lines 2553–2578](zi/src/ZiMultiplex.cc#L2553) · 4 counted lines

```cpp
bool ZiMultiplex::cxnAdd(ZiConnection *cxn, Socket s)
{
  m_cxns->add(cxn);

// … platform-specific source omitted …

  {
    ZmGuard<ZmRWLock> guard(m_cxnWatchLock);
    if (m_addCxnFn) m_addCxnFn(cxn);
  }
  return true;
}
```

### `cxnDel()`

[ZiMultiplex.cc lines 2580–2590](zi/src/ZiMultiplex.cc#L2580) · 3 counted lines

```cpp
void ZiMultiplex::cxnDel(Socket s)
{
// … platform-specific source omitted …

  if (ZmRef<ZiConnection> cxn = m_cxns->delVal(s)) {
    ZmGuard<ZmRWLock> guard(m_cxnWatchLock);
    if (m_delCxnFn) m_delCxnFn(cxn);
  }
}
```

### `listenerAdd()`

[ZiMultiplex.cc lines 2610–2630](zi/src/ZiMultiplex.cc#L2610) · 2 counted lines

```cpp
bool ZiMultiplex::listenerAdd(Listener *listener, Socket s)
{
  m_listeners->addNode(listener);

// … platform-specific source omitted …

  return true;
}
```

### `listenerDel()`

[ZiMultiplex.cc lines 2632–2640](zi/src/ZiMultiplex.cc#L2632) · 2 counted lines

```cpp
void ZiMultiplex::listenerDel(Socket s)
{
// … platform-specific source omitted …

  if (ZmRef<Listener> listener = m_listeners->del(s))
    listener->down();
}
```

### `disconnect_2()`

[ZiMultiplex.cc lines 2701–2750](zi/src/ZiMultiplex.cc#L2701) · 11 counted lines

```cpp
void ZiConnection::disconnect_2(bool peer)
{
  if (!m_rxUp.load_()) {
    notifyDisconnected(peer);
    return;
  }

  m_rxContext.complete();
  m_rxUp = 0;

  if (m_info.options.udp()) {
    executedDisconnect(peer);
    return;
  }

  ZiDEBUG(m_mx, ([socket = m_info.socket](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>() <<
      " disconnect()";
  }));
  
// … platform-specific source omitted …
}
```

### `errorDisconnect()`

[ZiMultiplex.cc lines 2763–2774](zi/src/ZiMultiplex.cc#L2763) · 4 counted lines

```cpp
void ZiConnection::errorDisconnect(int status, ZeError e, bool peer)
{
  notifyDisconnected(peer);
  if (e.errNo() != ZiENOTCONN)
    Error(
// … platform-specific source omitted …
      status, e);
}
```

### `executedDisconnect()`

[ZiMultiplex.cc lines 2776–2779](zi/src/ZiMultiplex.cc#L2776) · 1 counted lines

```cpp
void ZiConnection::executedDisconnect(bool peer)
{
  notifyDisconnected(peer);
}
```

### `notifyDisconnected()`

[ZiMultiplex.cc lines 2781–2802](zi/src/ZiMultiplex.cc#L2781) · 6 counted lines

```cpp
void ZiConnection::notifyDisconnected(bool peer)
{
// … platform-specific source omitted …
  ZmRef<ZiConnection> this_{this}; // maintain +ve ref count in scope
  if (!Zi::nullSocket(m_info.socket)) {
    m_mx->disconnected(this);
    Zi::closeSocket(m_info.socket);
    m_info.socket = Zi::nullSocket();
  }
  disconnected(peer);
}
```

### `disconnected()`

[ZiMultiplex.cc lines 2804–2816](zi/src/ZiMultiplex.cc#L2804) · 6 counted lines

```cpp
void ZiMultiplex::disconnected(ZiConnection *cxn)
{
  Socket s = cxn->info().socket;

  ZiDEBUG(this, ([socket = s](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>() <<
      " disconnected()";
  }));

  cxnDel(s);
  
  if (ZuUnlikely(m_stopping && !m_cxns->count_())) stop_1();
}
```

### `close_2()`

[ZiMultiplex.cc lines 2845–2860](zi/src/ZiMultiplex.cc#L2845) · 8 counted lines

```cpp
void ZiConnection::close_2(bool peer)
{
  if (!m_rxUp.load_()) {
    notifyDisconnected(peer);
    return;
  }
  
  m_rxContext.complete();
  m_rxUp = 0;

  ZiDEBUG(m_mx, ([socket = m_info.socket](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>() << " close()";
  }));

  executedDisconnect(peer);
}
```

## Shutdown drain

### `stop_1()`

[ZiMultiplex.cc lines 3119–3154](zi/src/ZiMultiplex.cc#L3119) · 7 counted lines

```cpp
void ZiMultiplex::stop_1()
{
// … platform-specific source omitted …

  {
    ListenerHash::Iter i(*m_listeners);
    while (ZmRef<Listener> listener = i()) {
      i.del();
      listener->down();
      Zi::closeSocket(listener->info().socket);
    }
  }

// … platform-specific source omitted …

  if (m_stopping) // paranoia
    m_stopping->post();
}
```

## Header types and storage

The 49 lines here are common source text. Two unguarded declarations refer to the IOCP-only accept request (`class Accept;` and `friend Accept;`). Only IOCP needs those two lines after extraction.

### Listener and ListenerHash

[ZiMultiplex.hh lines 740–778](zi/src/ZiMultiplex.hh#L740) · 25 counted lines

```cpp
  class Listener_;
  class Accept;
  class Connect_;

  class Listener_ : public ZuObject {
  friend ZiMultiplex;
  friend Accept;

    using Socket = Zi::Socket;

  public:
    static Zi::Socket SocketAxor(const Listener_ &l) {
      return l.info().socket;
    }

  protected:
    template <typename ...Args>
    Listener_(ZiMultiplex *mx, ZiConnectFn acceptFn, Args &&...args) :
	m_mx(mx), m_acceptFn(ZuMv(acceptFn)),
	m_info{ZuFwd<Args>(args)...}, m_up(1) { }

  private:
    ZiMultiplex *mx() const { return m_mx; }
    const ZiConnectFn &acceptFn() const { return m_acceptFn; }
    bool up() const { return m_up; }
    void down() { m_up = 0; }
    const ZiListenInfo &info() const { return m_info; }

    ZiMultiplex		*m_mx;
    ZiConnectFn		m_acceptFn;
    ZiListenInfo	m_info;
    bool		m_up;
  };
  ZmHashDerive(ListenerHash, Listener_,
    (ZmHashNode<Listener_,
      ZmHashKey<Listener_::SocketAxor,
	ZmHashHeapID<"ZiMultiplex.Listener",
	  ZmHashSharded<true>>>>));
  using Listener = ListenerHash::Node;
```

### Connect request

[ZiMultiplex.hh lines 825–875](zi/src/ZiMultiplex.hh#L825) · 11 counted lines

```cpp
  {
  friend inline ZuStringT<"ZiMultiplex.Connect"> ZmNHeapID(Connect_ *);

  friend ZiMultiplex;

    using Socket = Zi::Socket;

// … platform-specific source omitted …

  protected:
    template <typename ...Args> Connect_(
	ZiMultiplex *mx, ZiConnectFn fn, ZiFailFn failFn, Args &&...args) :
      m_mx(mx), m_fn(fn), m_failFn(failFn), m_info{ZuFwd<Args>(args)...} {
// … platform-specific source omitted …
    }

  private:
    void fail(bool transient) { m_failFn(transient); }

    const ZiConnectFn &fn() const { return m_fn; }
// … platform-specific source omitted …
    const ZiCxnInfo &info() const { return m_info; }
    ZiCxnInfo &info() { return m_info; }

// … platform-specific source omitted …

    ZiMultiplex		*m_mx;
    ZiConnectFn		m_fn;
    ZiFailFn		m_failFn;
    ZiCxnInfo		m_info;
// … platform-specific source omitted …
  };
```

### CxnHash

[ZiMultiplex.hh lines 887–889](zi/src/ZiMultiplex.hh#L887) · 3 counted lines

```cpp
  ZmHashDerive(CxnHash, ZmRef<ZiConnection>,
    (ZmHashKey<ZiConnection::SocketAxor,
	ZmHashHeapID<"ZiMultiplex.Connection">>));
```

### Connection watchers

[ZiMultiplex.hh lines 1126–1128](zi/src/ZiMultiplex.hh#L1126) · 3 counted lines

```cpp
  ZmRWLock		m_cxnWatchLock;
  Ztc::Mx::AddCxnFn	m_addCxnFn;
  Ztc::Mx::DelCxnFn	m_delCxnFn;
```

### Listener and connection registries

[ZiMultiplex.hh lines 1157–1162](zi/src/ZiMultiplex.hh#L1157) · 3 counted lines

```cpp
  ZmRef<ListenerHash>	m_listeners;
// … platform-specific source omitted …
  ZmRef<CxnHash>	m_cxns;	// connections
  unsigned		m_nAccepts = 0; // total #accepts for all listeners
```


### Per-connection I/O counters

The kernel plugins each own these fields. The increments are already included
in the `executedRecv()` and `executedSend()` excerpts above.

[ZiMultiplex.hh, Rx fields](zi/src/ZiMultiplex.hh#L632) · 2 counted lines

```cpp
  uint64_t		m_rxCalls;
  uint64_t		m_rxBytes;
```

[ZiMultiplex.hh, Tx fields](zi/src/ZiMultiplex.hh#L651) · 2 counted lines

```cpp
  uint64_t		m_txCalls;
  uint64_t		m_txBytes;
```
