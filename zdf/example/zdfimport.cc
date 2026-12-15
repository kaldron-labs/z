//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZiCSV.hh>

#include "zdfexample.hh"

using namespace ZuFieldProp;

struct Input {
  ZuTime	event;
  ZuTime	source;
};
ZfStruct(, Input,
  (event,	(Ctor<0>, CSV::ISO),	Time),
  (source,	(Ctor<1>, CSV::ISO),	Time));

static ZeException rowError(unsigned row, const char *field, const char *reason)
{
  return ZeEXCEPT(Error, "zdfimport", ([row, field, reason](auto &s) {
    s << "row " << row << ", field " << field << ": " << reason;
  }));
}

static bool parseTime(ZuCSpan text, ZuTime &time)
{
  ZuDateTime date;
  auto used = date.scan(ZuDateTimeScan::ISO{}, text);
  if (used <= 0 || unsigned(used) != text.length()) return false;
  time = date.as_time();
  return true;
}

template <typename RowFn>
static void scan(const char *path, RowFn rowFn)
{
  unsigned row = 0;
  auto result = ZiCSV::reader<Input>().readFile(path, [&row, &rowFn](const auto &fields) {
    ++row;
    auto [event, source] = fields.ctor();
    if (!*event) throw rowError(row, "event", "invalid timestamp");
    if (!*source) throw rowError(row, "source", "invalid timestamp");
    rowFn(row, event, source);
  });
  if (result.template is<ZeException>()) throw ZuMv(result.template p<ZeException>());
}

static int import(
  Zdf::Store &store, const char *path, ZuTime epoch)
{
  if (!*epoch) {
    scan(path, [&epoch](unsigned, ZuTime event, ZuTime source) {
      if (!*epoch || event < epoch) epoch = event;
      if (source < epoch) epoch = source;
    });
    if (!*epoch) {
      std::cout << "no rows\n";
      return 0;
    }
  }

  using namespace Zdf;
  ZfFactory schema;
  auto type = schema.addType(ZfFieldTC::Time);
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
      if (!frame->bind(frame->factory()).write([&ready, done](auto writer) {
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
  unsigned rows = 0;
  const auto eventIndex = frame->seriesIndex("event");
  const auto sourceIndex = frame->seriesIndex("source");
  auto eventSeries = frame->series<TimeSeries>(eventIndex);
  auto sourceSeries = frame->series<TimeSeries>(sourceIndex);
  auto factory = frame->factory();
  const auto eventSlot = factory->lookup("event");
  const auto sourceSlot = factory->lookup("source");
  try {
    ZuTime prev;
    auto append = [
      &prev, &rows, &frame, &writer, factory, eventSlot, sourceSlot
    ](unsigned row, ZuTime event, ZuTime source) {
      if (*prev && event < prev) throw rowError(row, "event", "timestamps must be ordered");
      auto attempt = [factory, eventSlot, sourceSlot, &writer, event, source](auto done) {
	auto tuple = ZfLocal(factory);
	factory->fields[eventSlot]->set.set<ZfFieldTC::Time>(tuple, eventSlot, event);
	factory->fields[sourceSlot]->set.set<ZfFieldTC::Time>(tuple, sourceSlot, source);
	done(writer.write(*tuple));
      };
      if (!zdfexample::wait<bool>([frame, &attempt](auto done) {
	frame->run([&attempt, done] { attempt(done); });
      })) throw rowError(row, "row", "append failed");
      prev = event;
      ++rows;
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
  if (!rows) std::cout << "no rows\n";

  ZuDateTimeFmt::ISO fmt;
  for (Zdf::Offset first = 0; first < rows;) {
    ZuFixed events[16], sources[16];
    const ReadColumn selection[]{
      {eventIndex, ZuSpan<ZuFixed>{events}},
      {sourceIndex, ZuSpan<ZuFixed>{sources}}
    };
    auto result = zdfexample::wait<ReadResult>([frame, first, &selection](auto done) {
      frame->run([frame, first, &selection, done] {
	frame->read(first, selection, done);
      });
    });
    if (result.is<ZeException>()) {
      zdfexample::report(ZuMv(result.p<ZeException>()));
      return 1;
    }
    auto range = result.p<Zdf::ReadRange>();
    if (!range.filled) return 1;
    for (unsigned i = 0; i < range.filled; ++i)
      std::cout << ZuDateTime{eventSeries->time(events[i].mantissa)}.fmt(fmt) << ' ' <<
	ZuDateTime{sourceSeries->time(sources[i].mantissa)}.fmt(fmt) << '\n';
    first = range.next;
  }
  return 0;
}

int main(int argc, char **argv)
{
  if (argc < 2 || argc > 3) {
    std::cerr << "Usage: zdfimport CSV [EPOCH]\n";
    return 1;
  }
  ZuTime epoch;
  if (argc == 3 && !parseTime(argv[2], epoch)) {
    std::cerr << "invalid epoch\n";
    return 1;
  }
  return zdfexample::main("zdfimport", [path = argv[1], epoch](Zdf::Store &store) {
    return import(store, path, epoch);
  });
}
