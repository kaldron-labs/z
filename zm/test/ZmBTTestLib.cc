#include <zof/ZmBackTrace.hh>

extern
#ifdef _WIN32
ZuImport_API
#endif
ZmBackTrace xfoo2(ZmBackTrace (*fn)());

using Fn = ZmBackTrace (*)();

ZmBackTrace baz(Fn fn) { return xfoo2(fn); }

ZmBackTrace bar(Fn fn) { return baz(fn); }

extern ZuExport_API
ZmBackTrace xfoo(Fn fn) { return bar(fn); }
