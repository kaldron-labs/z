//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zcomp.hh>

#include <zof/ZmLock.hh>

#include <zof/ZiFile.hh>
#include <zof/ZiModule.hh>

namespace Zcomp {

ZtEnumImplNS(Kind);

struct Binding {
  Zi::Path	path;
  PluginFn	fn = nullptr;
};

struct Bindings {
  ZmLock	lock;
    Binding	  slots[Kind::Zstd + 1];
};

static Bindings bindings;

#ifdef _WIN32
static constexpr const wchar_t *Plugins[]{
  L"Zcomp_snappy.dll", L"Zcomp_lz4.dll", L"Zcomp_zstd.dll"
};
#else
static constexpr const char *Plugins[]{
  "libZcomp_snappy.so", "libZcomp_lz4.so", "libZcomp_zstd.so"
};
#endif

static int pluginKind(const Zi::Path &path)
{
  auto base = path.cspan();
  if (base.find([](auto c) { return c == 0; }) >= 0) return -1;
  const auto sep = base.rfind([](auto c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
  });
  if (sep < 0) return -1;
  base.offset(sep + 1);
  for (unsigned i = 0; i < sizeof(Plugins)/sizeof(*Plugins); ++i)
    if (base.equals(Plugins[i])) return i;
  return -1;
}

static ZeException loadError(const Zi::Path &path, const char *msg, ZeString error = {})
{
  return ZeEXCEPT(Error, "Zcomp", ([name = ZeString{path}, msg, error = ZuMv(error)](
      auto &s) {
    s << '"' << name << "\": " << msg;
    if (error) s << ": " << error;
  }));
}

ZuUnion<ZmRef<Codec>, ZeException> Codec::load(Kind::T kind, const Zi::Path &dir)
{
  if (unsigned(kind) >= sizeof(Plugins)/sizeof(*Plugins))
    return ZeEXCEPT(Error, "Zcomp", "invalid codec kind");
  if (!dir) return ZeEXCEPT(Error, "Zcomp", "codec directory is not configured");
  return load(ZiFile::append(dir, Plugins[kind]));
}

ZuUnion<ZmRef<Codec>, ZeException> Codec::load(const Zi::Path &name)
{
  const int kind = pluginKind(name);
  if (kind < 0) return loadError(name, "invalid plugin filename or missing directory");

  PluginFn fn;
  {
    ZmGuard guard{bindings.lock};
    auto &slot = bindings.slots[kind];
    if (slot.fn) {
      if (slot.path != name) return loadError(name, "codec already bound to another path");
    } else {
      ZiModule module;
      ZeString error;
      if (module.load(name, 0, &error) < 0)
	return loadError(name, "module load failed", ZuMv(error));
      fn = reinterpret_cast<PluginFn>(module.resolve(ZcompPluginFnSym, &error));
      if (!fn) {
	module.unload();
	return loadError(name, "cannot resolve " ZcompPluginFnSym, ZuMv(error));
      }
      slot.path = name;
      slot.fn = fn;
    }
    fn = slot.fn;
  }

  ZmRef<Codec> codec;
  ZeException error;
  try {
    codec = (*fn)();
    if (!codec) return loadError(name, "factory returned null");
    if (codec->kind() != kind)
      return loadError(name, "factory returned the wrong codec kind");
    error = codec->init();
    if (!error) return codec;
  } catch (const ZeException &e) {
    error = e;
  }
  if (codec) codec->final();
  return ZeEXCEPT(Error, "Zcomp", ([path = ZeString{name}, error = ZuMv(error)](auto &s) {
    s << '"' << path << "\": codec setup failed";
    if (!!error) {
      s << ": ";
      error.l(s, error);
    }
  }));
}

} // Zcomp
