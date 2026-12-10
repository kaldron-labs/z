#include <zof/ZmBackTrace.hh>

using Fn = ZmBackTrace (*)();

ZmBackTrace baz2(Fn fn) { return fn(); }

ZmBackTrace bar2(Fn fn) { return baz2(fn); }

extern ZuExport_API
ZmBackTrace xfoo2(Fn fn) { return bar2(fn); }
