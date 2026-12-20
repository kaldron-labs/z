//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>


#include "zdfarrowtest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

static const FieldMeta fields[] = {
  {"price", ZfFieldTC::Int32Vec}, {"venue", ZfFieldTC::StringVec},
  {"payload", ZfFieldTC::StringVec}, {"rate", ZfFieldTC::FloatVec},
  {"time", ZfFieldTC::DateTimeVec}, {"elapsed", ZfFieldTC::TimeVec},
  {"flag", ZfFieldTC::BoolVec}, {"octet", ZfFieldTC::UInt8Vec},
  {"value", ZfFieldTC::Int64Vec}
};

static bool checkSchema(Metadata meta)
{
  if (meta.fields.length() != 9) return false;
  for (unsigned i = 0; i < 9; ++i)
    if (fields[i].name != meta.fields[i].name || fields[i].type != meta.fields[i].type ||
	meta.fields[i].indexType != (i == 1 ? ZfFieldTC::Int8Vec : -1)) return false;
  return true;
}

static bool check(const Batch &batch)
{
  if (batch->rows != 3 || batch->columns.length() != 9) return false;
  auto price = values<int32_t>(batch, 0);
  auto codes = values<int8_t>(batch, 1);
  auto dict = batch->columns[1]->dictionary;
  if (!dict) return false;
  auto labels = dict->data.p<ZuSpan<ZuCSpan>>();
  auto text = values<ZuCSpan>(batch, 2);
  auto rate = values<double>(batch, 3);
  auto time = values<ZuDateTime>(batch, 4);
  auto duration = values<ZuTime>(batch, 5);
  auto flags = values<uint8_t>(batch, 6);
  auto octets = values<uint8_t>(batch, 7);
  auto numeric = values<int64_t>(batch, 8);
  if (labels.length() != 3 || labels[0] != "XNAS" || labels[1] || labels[2] != "BATS" ||
      price[0] != 95 || !ZuCmp<int32_t>::null(price[1]) || price[2] != 97 ||
      codes[0] != 0 || !ZuCmp<int8_t>::null(codes[1]) || codes[2] != 2 ||
      text[0].length() != 4096 || text[1] || text[2] != "tail" ||
      !signbit(rate[0]) || !ZuCmp<double>::null(rate[1]) || rate[2] != 1.5 ||
      time[0].as_time() != ZuTime(-1, 900000000) ||
      time[2].as_time() != ZuTime(1, 100000000) ||
      duration[0] != ZuTime(-1, 999999999) || *duration[1] || duration[2] != ZuTime(0, 321) ||
      flags[0] || flags[1] != 255 || flags[2] != 1 ||
      octets[0] != 2 || octets[1] != 255 || octets[2] != 254 ||
      numeric[0] != -1 || !ZuCmp<int64_t>::null(numeric[1]) || numeric[2] != 321) return false;
  for (auto byte : text[0]) if (byte != 'x') return false;
  return true;
}

template <typename Writer>
static bool publish(Writer &writer, int codec, Batch first, Batch second)
{
  return ok(writer.open(*first, {fields}, codec, {})) &&
    ok(writer.write(ZuMv(first), {})) && ok(writer.write(ZuMv(second), {})) &&
    ok(writer.finish({}));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  auto peer = getenv("ZDF_ARROW_PEER");
  auto options = plugins();
  bool ready = peer && options.lz4 && options.zstd;
  ZuCHECK(ready, "ZDF_ARROW_PEER and both build-tree codec plugins are required");
  if (!ready) return 1;
  ZuCHECK(launch(peer, "version"));

  const char *modes[] = {"plain", "lz4", "zstd"};
  {
    ZuTestRT(matrix);
    for (const auto format : {"stream", "file"}) {
      for (int codec = Compression::Plain; codec <= Compression::Zstd; ++codec) {
	auto file = !strcmp(format, "file");
	auto mode = modes[codec + 1];
	auto path = ZtString<ZtStringHeapID<"ZdfArrow.Test">>{} <<
	"zdf_arrow-peer-" << Zm::getPID() << '-' << format << '-' << mode;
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
	ZtArray<Batch, ZtArrayHeapID<"ZdfArrow.Test.Batches">> got;
	ZtCArray<ZtArrayHeapID<"ZdfArrow.Test.Text">> payloads[2];
	BatchFn store{[&got, &payloads](Batch batch) {
	  if (got.length() < 2) batch->columns[2]->retain(payloads[got.length()]);
	  got.push(ZuMv(batch));
	}};
	bool decoded;
	if (file) {
	FileReader reader{options};
	decoded = ok(reader.open(Zi::Path{path}, size)) && reader.batches() == 2 &&
	  checkSchema(reader.metadata()) &&
	  ok(reader.read(1, store)) && ok(reader.read(0, store));
	} else {
	Bytes bytes;
	bytes.length(size);
	decoded = input.read(bytes.data(), size) == size;
	bool schema = false;
	StreamReader reader{[&schema](Metadata m) { schema = checkSchema(m); },
	  store, {}, options};
	if (decoded) decoded = ok(reader.feed(Buffer{bytes})) && ok(reader.finish()) && schema;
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
