The goal of this project is to improve `ZiMultiplex` code organization:
- factor out and isolate the epoll back-end in a `ZiMxPlugin` named `ZiMxEpoll`
- factor out and isolate IOCP in a `ZiMxPlugin` named `ZiMxIOCP` (can't be tested in this environment)

`ZiMultiplex` without a `ZiMxPlugin` currently runs with a built-in backend that
- on Linux is epoll-based
- on Windows is IOCP-based

if a plugin is supplied by the app, that is used in preference to the built-in code.

currently, the only plugin is `zutcp`'s `Zutcp::Instance`, a user mode TCP/UDP stack.

When this work is complete, `ZiMultiplex` will either:
- be constructed without a plugin, in which case it will load the default plugin for the OS
  - epoll on Linux
  - IOCP on Windows
- be constructed with a specific app-specified plugin, in which case it will use that plugin

`ZiMultiplex` constructor will change:

`ZiMultiplex.hh`:
```
class ZiMultiplex ... {
  ...
  static ZmRef<ZiMxPlugin> defltPlugin(const ZiMxParams &);
  ...
};
```

`ZiMultiplex.cc`:
```
...
#ifdef ZiMultiplex_EPoll
#include <zlib/ZiMxEpoll.hh>
#endif
#ifdef ZiMultiplex_IOCP
#include <zlib/ZiMxIOCP.hh>
#endif
...
ZmRef<ZiMxPlugin> ZiMultiplex::defltPlugin(const ZiMxParams &params) {
#ifdef ZiMultiplex_EPoll
  return new ZiMxEpoll(params);
#endif
#ifdef ZiMultiplex_IOCP
  return new ZiMxIOCP(params);
#endif
}

ZiMultiplex::ZiMultiplex(ZiMxParams mxParams, ZmRef<ZiMxPlugin> plugin) :
  ZmScheduler(ZuMv(mxParams.scheduler())),
  m_plugin(plugin ? ZuMv(plugin) : defltPlugin(mxParams)),
  ...
```

This means that `ZiMultiplex` I/O operations will always dispatch via a plugin going forward

IMPORTANT post-constructor, `ZiMultiplex::m_plugin` will be stable, immutable and non-null, DO NOT redundantly validate it on every call

Acceptance:
- All epoll code isolated in `ZiMxEpoll.{hh,cc}`
- All IOCP code isolated in `ZiMxIOCP.{hh,cc}`
- All `ZiMultiplex` calls dispatch via `m_plugin` without redundant checking for null `m_plugin`
