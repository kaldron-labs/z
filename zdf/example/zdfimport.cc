//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZiCSV.hh>

#include "zdfexample.hh"

using namespace ZuFieldProp;

struct Input {
  ZuDateTime	event;
  ZuDateTime	source;
};
ZfStruct(, Input,
  (event,	(Ctor<0>, CSV::ISO),	DateTime),
  (source,	(Ctor<1>, CSV::ISO),	DateTime));

static ZeException inputError(unsigned record, const char *field, const char *reason)
{
  return ZeEXCEPT(Error, "zdfimport", ([record, field, reason](auto &s) {
    s << "record " << record << ", field " << field << ": " << reason;
  }));
}

static bool parseTime(ZuCSpan text, ZuDateTime &time)
{
  ZuDateTime date;
  auto used = date.scan(ZuDateTimeScan::ISO{}, text);
  if (used <= 0 || unsigned(used) != text.length()) return false;
  time = date;
  return true;
}

template <typename RecordFn>
static void scan(const char *path, RecordFn recordFn)
{
  unsigned record = 0;
  auto result = ZiCSV::reader<Input>().readFile(path, [&record, &recordFn](const auto &fields) {
    ++record;
    auto [event, source] = fields.ctor();
    if (!*event) throw inputError(record, "event", "invalid timestamp");
    if (!*source) throw inputError(record, "source", "invalid timestamp");
    recordFn(record, event, source);
  });
  if (result.template is<ZeException>()) throw ZuMv(result.template p<ZeException>());
}

static int import(
  Zdf::Store &store, const char *path, ZuDateTime epoch)
{
  if (!*epoch) {
    scan(path, [&epoch](unsigned, ZuDateTime event, ZuDateTime source) {
      if (!*epoch || event < epoch) epoch = event;
      if (source < epoch) epoch = source;
    });
    if (!*epoch) {
      std::cout << "no tuples\n";
      return 0;
    }
  }

  using namespace Zdf;
  ZfFactory schema;
  auto type = schema.addType(ZfFieldTC::DateTime);
  schema.addField(type, "event", ZfVFieldProp::Series() | ZfVFieldProp::Index());
  schema.addField(type, "source", ZfVFieldProp::Series());
  schema.finish();
  auto frame = zdfexample::wait<ZmRef<DataFrame>>([&store, &schema, epoch](auto done) {
    store.openDF({"csv", "history"}, {1, 0, 0}, &schema, OpenMode::CreateIfMissing, epoch, done);
  });
  if (!frame) return 1;

  bool ready = false;
  auto writer = zdfexample::wait<FrameWriter<ZfVTuple>>([frame, &ready](auto done) {
    frame->run([frame, &ready, done] {
      if (!frame->write([&ready, done](auto writer) {
	ready = true;
	done(ZuMv(writer));
      }, [&ready, done](ZeException error) {
	zdfexample::report(ZuMv(error));
	if (!ready) done(FrameWriter<ZfVTuple>{});
      })) done(FrameWriter<ZfVTuple>{});
    });
  });
  if (!writer) return 1;

  int status = 0;
  unsigned tuples = 0;
  const auto eventIndex = frame->seriesIndex("event");
  const auto sourceIndex = frame->seriesIndex("source");
  auto eventSeries = frame->series<TimeSeries>(eventIndex);
  auto sourceSeries = frame->series<TimeSeries>(sourceIndex);
  auto factory = frame->factory();
  const auto eventSlot = factory->lookup("event");
  const auto sourceSlot = factory->lookup("source");
  try {
    ZuDateTime prev;
    auto append = [
      &prev, &tuples, &frame, &writer, factory, eventSlot, sourceSlot
    ](unsigned record, ZuDateTime event, ZuDateTime source) {
      if (*prev && event < prev) throw inputError(record, "event", "timestamps must be ordered");
      auto attempt = [factory, eventSlot, sourceSlot, &writer, event, source](auto done) {
	auto tuple = ZfLocal(factory);
	factory->fields[eventSlot]->set.set<ZfFieldTC::DateTime>(tuple, eventSlot, event);
	factory->fields[sourceSlot]->set.set<ZfFieldTC::DateTime>(tuple, sourceSlot, source);
	done(writer.write(*tuple));
      };
      if (!zdfexample::wait<bool>([frame, &attempt](auto done) {
	frame->run([&attempt, done] { attempt(done); });
      })) throw inputError(record, "tuple", "append failed");
      prev = event;
      ++tuples;
    };
    scan(path, append);
  } catch (const ZeException &error) {
    std::cerr << error << '\n';
    status = 1;
  }

  zdfexample::wait<>([&frame, &writer](auto done) {
    frame->run([&writer, done] { writer.stop(done); });
  });
  if (status) return status;
  if (!tuples) std::cout << "no tuples\n";

  ZuDateTimeFmt::ISO fmt;
  for (Zdf::Offset first = 0; first < tuples;) {
    ZuDecimal events[16], sources[16];
    const ReadSeries selection[]{
      {eventIndex, ZuSpan<ZuDecimal>{events}},
      {sourceIndex, ZuSpan<ZuDecimal>{sources}}
    };
    auto result = zdfexample::wait<DFReaderContext>([frame, first, &selection](auto done) {
      frame->run([frame, first, &selection, done] {
	frame->read(first, selection, done);
      });
    });
    if (result.error.is<ZeException>()) {
      zdfexample::report(ZuMv(result.error.p<ZeException>()));
      return 1;
    }
    if (!result.outRows) return 1;
    for (unsigned i = 0; i < result.outRows; ++i)
      std::cout << eventSeries->time(events[i]).fmt(fmt) << ' ' <<
	sourceSeries->time(sources[i]).fmt(fmt) << '\n';
    first = result.next;
  }
  return 0;
}

int main(int argc, char **argv)
{
  if (argc < 2 || argc > 3) {
    std::cerr << "Usage: zdfimport CSV [EPOCH]\n";
    return 1;
  }
  ZuDateTime epoch;
  if (argc == 3 && !parseTime(argv[2], epoch)) {
    std::cerr << "invalid epoch\n";
    return 1;
  }
  return zdfexample::main("zdfimport", [path = argv[1], epoch](Zdf::Store &store) {
    return import(store, path, epoch);
  });
}
