//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfPqTestStore_HH
#define ZdfPqTestStore_HH

#include <zof/ZdfDBStore.hh>
#include <zof/ZdfPq.hh>

namespace ZdfPqTest {

inline ZdfPq::ResolveFn resolve(ZdfDB::Store &store)
{
  return {&store, [](
    ZdfDB::Store *store, Zdf::TableKey key, ZuSemVer version, ZfVSchema *schema,
    Zdf::OpenEpoch epoch, const void *row, ZdfDB::OpenTblFn done)
  {
    if (schema)
      store->openTbl(ZuMv(key), version, schema,
	ZdfDB::OpenMode::CreateIfMissing, epoch, row, ZuMv(done));
    else
      store->openTbl(ZuMv(key), ZuMv(done));
  }};
}

inline void save(
  Zi::Path path, ZdfDB::Store &store, Zdf::TableKey key,
  ZdfPq::ConvModes modes, ZdfPq::SaveFn done,
  ZdfPq::Compression::T codec = ZdfPq::Compression::Snappy)
{
  auto codecDir = store.codecDir();
  store.openTbl(ZuMv(key), [
    path = ZuMv(path), codecDir = ZuMv(codecDir), modes = ZuMv(modes),
    done = ZuMv(done), codec
  ](ZmRef<ZdfDB::Table> table) mutable {
    ZdfPq::save(ZuMv(path), ZuMv(codecDir), ZuMv(table),
      ZuMv(modes), ZuMv(done), codec);
  });
}

#ifdef Zdf_TEST
inline void saveAcrossEdit(
  Zi::Path path, ZdfDB::Store &store, Zdf::TableKey key,
  ZdfPq::Test::EditFn edit, ZdfPq::SaveFn done)
{
  store.openTbl(ZuMv(key), [
    path = ZuMv(path), codecDir = store.codecDir(),
    edit = ZuMv(edit), done = ZuMv(done)
  ](ZmRef<ZdfDB::Table> table) mutable {
    ZdfPq::Test::saveAcrossEdit(ZuMv(path), ZuMv(codecDir), ZuMv(table),
      ZuMv(edit), ZuMv(done));
  });
}
#endif

} // namespace ZdfPqTest

#endif /* ZdfPqTestStore_HH */
