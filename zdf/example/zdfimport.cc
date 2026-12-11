//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZfCSV.hh>
#include <zof/ZiFile.hh>

#include "zdfexample.hh"

using namespace ZuFieldProp;

struct Input {
  ZtString<>	event;
  ZtString<>	source;
};
ZfStruct(, Input,
  (event,	(Ctor<0>),	String),
  (source,	(Ctor<1>),	String));

struct Sample {
  ZuTime	source;
};
ZfStruct(, Sample, (source, (Ctor<0>, Series), Time));

using Frame = Zdf::DataFrame<Sample, true>;
using Event = Zdf::TimeField<Sample>;
using Source = ZfField(Sample, source);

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
  ZiFile file;
  auto ioError = [path, &file] {
    return ZeEXCEPT(Error, "zdfimport",
      ([name = ZeString{path}, error = file.error()](auto &s) {
	s << name << ": " << error;
      }));
  };
  if (file.open(path, ZiFile::ReadOnly | ZiFile::GC) != Zi::OK) throw ioError();

  auto reader = ZfCSV::reader<Input, ZuFacet::Core>();
  unsigned row = 0;
  auto emit = [&row, &rowFn](const auto &fields) {
    ++row;
    auto input = fields.ctor();
    ZuTime event, source;
    if (!parseTime(input.event, event)) throw rowError(row, "event", "invalid timestamp");
    if (!parseTime(input.source, source)) throw rowError(row, "source", "invalid timestamp");
    rowFn(row, event, source);
  };

  constexpr unsigned Limit = ZfCSV::Config<ZuFacet::Core>::MaxRowLen;
  auto buf = ZmScratch(char, Limit + 1);
  unsigned length = 0;
  for (;;) {
    auto n = file.read(buf.data() + length, Limit - length);
    if (n == Zi::IOError) throw ioError();
    if (n == Zi::EndOfFile) {
      if (!length) return;
      if (buf.data()[length - 1] != '\n') buf.data()[length++] = '\n';
      if (reader.process({buf.data(), length}, emit) == length) return;
      throw rowError(row + 1, "CSV", "malformed record");
    }
    length += n;
    // Keep a trailing carriage return buffered until a possible line feed arrives.
    auto size = length - (buf.data()[length - 1] == '\r');
    auto used = reader.process({buf.data(), size}, emit);
    length -= used;
    if (length == Limit) throw rowError(row + 1, "CSV", "record exceeds input buffer");
    if (length && used) memmove(buf.data(), buf.data() + used, length);
  }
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

  auto frame = zdfexample::wait<ZmRef<Frame>>([&store, epoch](auto done) {
    store.openDF<Sample, true, true>(0, "history", epoch, done);
  });
  if (!frame) return 1;

  bool ready = false;
  auto writer = zdfexample::wait<ZmRef<Frame::Writer>>([frame, &ready](auto done) {
    frame->run([frame, &ready, done] {
      if (!frame->write([&ready, done](auto writer) {
	ready = true;
	done(ZuMv(writer));
      }, [&ready, done](ZeException error) {
	zdfexample::report(ZuMv(error));
	if (!ready) done(ZmRef<Frame::Writer>{});
      })) done(ZmRef<Frame::Writer>{});
    });
  });
  if (!writer) return 1;

  int status = 0;
  unsigned rows = 0;
  auto eventSeries = frame->series<Event>();
  auto sourceSeries = frame->series<Source>();
  try {
    ZuTime prev;
    auto append = [
      &prev, &rows, &eventSeries, &sourceSeries, &frame, &writer
    ](unsigned row, ZuTime event, ZuTime source) {
      if (*prev && event < prev) throw rowError(row, "event", "timestamps must be ordered");
      int64_t offset;
      if (!eventSeries->timeOffset(event, offset))
	throw rowError(row, "event", "timestamp is outside the representable epoch range");
      if (!sourceSeries->timeOffset(source, offset))
	throw rowError(row, "source", "timestamp is outside the representable epoch range");
      // Two nonnegative offsets at most INT64_MAX always have a representable delta.
      if (!zdfexample::wait<bool>([frame, writer, event, source](auto done) {
	frame->run([writer, event, source, done] {
	  writer->write(Sample{source}, event);
	  done(!writer->failed());
	});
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
    frame->run([frame, writer = ZuMv(writer), done]() mutable {
      frame->stopWriting([writer = ZuMv(writer), done] { done(); });
    });
  });
  if (status) return status;
  if (!rows) std::cout << "no rows\n";

  ZuDateTimeFmt::ISO fmt;
  for (Zdf::Offset first = 0; first < rows;) {
    ZuFixed events[16], sources[16];
    auto result = zdfexample::wait<Zdf::ReadResult>([frame, first, &events, &sources](auto done) {
      frame->run([frame, first, &events, &sources, done] {
	frame->read<Event, Source>(
	  first, {ZuSpan<ZuFixed>{events}, ZuSpan<ZuFixed>{sources}}, done);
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
