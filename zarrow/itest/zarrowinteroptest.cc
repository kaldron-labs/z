//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>


#include "zarrowtest.hh"

using namespace ZuTestUtil;
using namespace ZarrowTest;

static bool check(const RecordBatch &batch)
{
  auto col = batch.columns();
  if (batch.rows() != 3 || col.length() != 5) return false;
  if (col[0].type() != ZfFieldTC::Int32 || !col[1].dictionary() ||
      col[2].type() != ZfFieldTC::String || col[3].type() != ZfFieldTC::Float ||
      col[4].type() != ZfFieldTC::Time) return false;
  auto price = col[0].values<int32_t>();
  auto rate = col[3].values<double>();
  auto time = col[4].values<ZuTime>();
  auto label = col[1].labels();
  auto payload = col[2].bytes(0);
  if (!label || label->labels().rows() != 3 || !label->labels().null(1) ||
      price[0] != 95 || !col[0].null(1) || price[2] != 97 ||
      col[1].text(0) != "XNAS" || !col[1].null(1) || col[1].text(2) != "BATS" ||
      payload.length() != 4096 || !col[2].null(1) || col[2].text(2) != "tail" ||
      !signbit(rate[0]) || !col[3].null(1) || rate[2] != 1.5 ||
      time[0].sec() != -1 || time[0].nsec() != 900000000 ||
      time[2].sec() != 1 || time[2].nsec() != 100000000) return false;
  for (auto byte : payload) if (byte != 'x') return false;
  return true;
}

template <typename Writer>
static bool publish(Writer &writer, int codec, RecordBatch first, RecordBatch second)
{
  return ok(writer.open(first.schema(), codec, {})) &&
    ok(writer.write(ZuMv(first), {})) && ok(writer.write(ZuMv(second), {})) &&
    ok(writer.finish({}));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  auto peer = getenv("ZARROW_PEER");
  auto options = plugins();
  bool ready = peer && options.lz4 && options.zstd;
  ZuCHECK(ready, "ZARROW_PEER and both build-tree codec plugins are required");
  if (!ready) return 1;
  ZuCHECK(launch(peer, "version"));

  const char *modes[] = {"plain", "lz4", "zstd"};
  {
    ZuTestRT(matrix);
    for (const auto format : {"stream", "file"}) {
      for (int codec = Compression::Plain; codec <= Compression::Zstd; ++codec) {
	auto file = !strcmp(format, "file");
	auto mode = modes[codec + 1];
	auto path = ZtString<ZtStringHeapID<"Zarrow.Test">>{} <<
	"zarrow-peer-" << Zm::getPID() << '-' << format << '-' << mode;
	auto output = path + "-native";
	ZuGuard cleanup{[&path, &output] {
	ZiFile::remove(Zi::Path{path});
	ZiFile::remove(Zi::Path{output});
	}};
	bool produced = launch(peer, "write", format, mode, path.data());
	ZuCheckRT(produced, log_(format, ' ', mode, " peer write"));
	if (!produced) continue;
	ZiFile input{Zi::Path{path}, ZiFile::ReadOnly | ZiFile::GC};
	auto size = input.size();
	if (size <= 0 || size > UINT_MAX) return 1;
	ZtArray<RecordBatch, BatchHeap> got;
	BatchFn store{[&got](RecordBatch batch) {
	batch.own();
	got.push(ZuMv(batch));
	}};
	bool decoded;
	if (file) {
	FileReader reader{options};
	decoded = ok(reader.open(Zi::Path{path}, size)) && reader.batches() == 2 &&
	  ok(reader.read(1, store)) && ok(reader.read(0, store));
	} else {
	Bytes bytes;
	bytes.length(size);
	decoded = input.read(bytes.data(), size) == size;
	StreamReader reader{{}, store, {}, options};
	if (decoded) decoded = ok(reader.feed(Buffer{bytes})) && ok(reader.finish());
	}
	decoded = decoded && got.length() == 2 && check(got[0]) && check(got[1]);
	ZuCheckRT(decoded, log_(format, ' ', mode, " peer to native"));
	if (!decoded) continue;
	Bytes bytes;
	bool encoded;
	if (file) {
	FileWriter writer{collect(bytes), options};
	encoded = publish(writer, codec, ZuMv(got[0]), ZuMv(got[1]));
	} else {
	StreamWriter writer{collect(bytes), options};
	encoded = publish(writer, codec, ZuMv(got[0]), ZuMv(got[1]));
	}
	{
	ZiFile dest{Zi::Path{output}, ZiFile::Write | ZiFile::GC};
	encoded = encoded && dest && dest.write(bytes.data(), bytes.length()) == Zi::OK;
	}
	ZuCheckRT(encoded && launch(peer, "check", format, mode, output.data()),
	log_(format, ' ', mode, " native to peer"));
      }
    }
  }
}
