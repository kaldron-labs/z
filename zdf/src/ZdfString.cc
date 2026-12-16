//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmHash.hh>
#include <zof/Zfb.hh>
#include <zof/ZdfString.hh>
#include <zof/ZdfRead.hh>
#include <zof/ZdfStore.hh>

namespace Zdf {

struct DictEntry {
  uint32_t	code;
  DictString	text;

  static ZuCSpan KeyAxor(const DictEntry &entry) { return entry.text; }
};
ZmHashDerive(DictHash, DictEntry,
  (ZmHashKey<DictEntry::KeyAxor,
    ZmHashID<"Zdf.Dict", ZmHashHeapID<"Zdf.Dict.Node">>>));

struct StringSeries::Dictionary : public ZmHeap<Dictionary>, public DictHash {
friend inline ZuStringT<"Zdf.Dict"> ZmHeapID(Dictionary *);
};

struct StringSeries::Physical : public ZmHeap<Physical>, public Codes {
friend inline ZuStringT<"Zdf.String.Codes"> ZmHeapID(Physical *);

  Physical(Store *store, ZdbRowRef<DB::Series> row) : Codes{store, ZuMv(row)} { }
};

StringSeries::StringSeries(Store *store, ZdbRowRef<DB::Series> row) :
  m_codes{new Physical{store, ZuMv(row)}}, m_entries{new Dictionary} { }

StringSeries::~StringSeries() = default;

bool StringSeries::invoked() const { return m_codes->invoked(); }

void StringSeries::open(OpenFn fn, bool create)
{
  m_codes->open([self = ZmRef(this), create, fn = ZuMv(fn)](ZmRef<Codes> codes) mutable {
    if (!codes) { fn(nullptr); return; }
    if (create) fn(ZuMv(self));
    else self->load(ZuMv(fn));
  });
}

void StringSeries::load(OpenFn fn)
{
  // The series is private to this scan until openEnd hands it back on its
  // shard. Copy text while the tuple still borrows the query buffer.
  store()->dictTbl()->nextRows<0>(
    ZuFwdTuple(id(), uint32_t(0)), true, IndexBlkSize,
    ZuLambda{[
      series = ZmRef(this), fn = ZuMv(fn), received = false
    ](auto &&self, auto result, unsigned) mutable {
      if (!series) return;
      using Row = ZuStructTuple<DB::Dict>;
      auto codes = series->m_codes.ptr();
      bool ok = codes->admitting();
      if (ok) {
	if (result.template is<Row>()) {
	  const auto &row = result.template p<Row>();
	  if (series->loadEntry(row.template p<1>(), row.template p<2>())) {
	    received = true;
	    return;
	  }
	  ok = false;
	} else if (received) {
	  received = false;
	  auto last = uint32_t(series->m_views.length() - 1);
	  series->store()->dictTbl()->nextRows<0>(
	    ZuFwdTuple(series->id(), last), false, IndexBlkSize, ZuMv(self));
	  return;
	}
      }
      codes->openEnd(ok, [
	series = ZuMv(series), fn = ZuMv(fn)
      ](ZmRef<Codes> loaded) mutable {
	if (loaded) fn(ZuMv(series));
	else fn(nullptr);
      });
    }});
}

Event StringSeries::check(uint64_t length, Offset offset) const
{
  const auto limits = store()->dictLimits();
  auto entries = m_views.length();
  if (entries < limits.dictEntries && length <= limits.dictBytes - m_bytes) return {};
  return ZeEXCEPT(Error, "Zdf", ([
    name = IDString{name()}, offset, entries, length, bytes = m_bytes, limits
  ](auto &s) {
    s << name << ": ";
    if (entries >= limits.dictEntries)
      s << "dictEntries limit " << limits.dictEntries << " exceeded (" << entries << " + 1)";
    else
      s << "dictBytes limit " << limits.dictBytes << " exceeded (" << bytes << " + " << length
	<< ')';
    s << " at offset " << offset;
  }));
}

bool StringSeries::loadEntry(uint32_t code, ZuCSpan text)
{
  if (code != m_views.length() || !text.length() || m_entries->findPtr(text)) {
    ZiLogEvent(m_codes->error("invalid dictionary entry", code));
    return false;
  }
  if (auto error = check(text.length(), code); !!error) {
    ZiLogEvent(error);
    return false;
  }
  publish(DictString{text});
  return true;
}

ZuCSpan StringSeries::publish(DictString text)
{
  auto entry = m_entries->add(DictEntry{uint32_t(m_views.length()), ZuMv(text)});
  ZuCSpan view = entry->key();
  m_views.push(view);
  m_bytes += view.length();
  return view;
}

bool StringSeries::decode(int128_t code, ZuCSpan &text) const
{
  if (code == ZuCmp<int128_t>::null()) text = {};
  else if (ZuUnlikely(code < 0 || code >= m_views.length())) return false;
  else text = m_views[uint32_t(code)];
  return true;
}

ZmRef<StringSeries::Writer> StringSeries::claimWriter(ErrorFn fn)
{
  auto writer = m_codes->claimWriter([self = ZmRef(this), fn = ZuMv(fn)](Event event) {
    fn(ZuMv(event));
  });
  if (!writer) return {};
  return new Writer{this, ZuMv(writer)};
}

void StringSeries::prepareWriter(ZmRef<Writer> writer, WriteFn fn, ErrorFn error)
{
  ZmRef<Codes::Writer> physical = writer->physical();
  m_codes->prepareWriter(ZuMv(physical), [
    writer = ZuMv(writer), fn = ZuMv(fn)
  ](ZmRef<Codes::Writer> ready) mutable {
    if (ready) fn(ZuMv(writer));
    else fn(nullptr);
  }, ZuMv(error));
}

bool StringSeries::write(WriteFn fn, ErrorFn error)
{
  return m_codes->write([self = ZmRef(this), fn = ZuMv(fn)](ZmRef<Codes::Writer> ready) {
    fn(new Writer{self, ZuMv(ready)});
  }, [self = ZmRef(this), error = ZuMv(error)](Event event) {
    error(ZuMv(event));
  });
}

StopFn StringSeries::retain(StopFn fn) const
{
  if (!fn) return {};
  return [self = ZmRef(this), fn = ZuMv(fn)] { fn(); };
}

Event StringSeries::Writer::prepare(ZuCSpan text, Pending &pending, Offset offset)
{
  ZmAssert(m_series->invoked());
  if (!m_series->opened()) return m_series->m_codes->reopenError();
  if (!text.length()) {
    pending.code = ZuCmp<int128_t>::null();
    return {};
  }
  if (!text.data() || text.length() >= Zfb::Wire::MaxSize - sizeof(Zfb::Offset) - 1)
    return m_series->m_codes->error("invalid dictionary label", offset);
  if (auto entry = m_series->m_entries->findPtr(text)) {
    pending.code = entry->data().code;
    pending.text = entry->key();
    return {};
  }
  if (auto error = m_series->check(text.length(), offset); !!error) return error;
  pending.code = m_series->dictEntries();
  pending.owned = text;
  return {};
}

bool StringSeries::Writer::commit(Pending &pending)
{
  if (!pending.owned.length()) return true;
  ZmRef<Writer> hold{this};
  auto table = m_series->store()->dictTbl();
  ZdbRowRef<DB::Dict> row = new ZdbRow<DB::Dict>{table, Shard(m_series->shard())};
  bool accepted = false;
  const auto code = uint32_t(pending.code);
  // Zdb inserts synchronously on this shard. Publish only after local
  // acceptance, before a referencing write can roll over a full block.
  table->insert(ZuMv(row), [this, code, &pending, &accepted](ZdbRow<DB::Dict> *row) {
    if (!row) return;
    new (row->ptr_()) DB::Dict{m_series->id(), code, pending.owned};
    accepted = m_series->opened() && row->commit();
  });
  if (!accepted) {
    auto codes = m_series->m_codes.ptr();
    codes->saveFailed(codes->error("save dictionary entry failed", code));
    return false;
  }
  pending.text = m_series->publish(ZuMv(pending.owned));
  return true;
}

bool StringSeries::Writer::write(ZuCSpan text)
{
  if (ZuUnlikely(!m_writer->ready())) return false;
  ZmRef<Writer> hold{this};
  Pending pending{};
  if (auto event = prepare(text, pending, offset()); !!event) {
    m_writer->fail(ZuMv(event));
    return false;
  }
  return commit(pending) && m_writer->write(pending.code);
}

bool StringSeries::Writer::insertAt(Offset rank, ZuCSpan text, LookupFn fn)
{
  if (!m_writer->ready()) return false;
  ZmRef<Writer> hold{this};
  if (!m_series->opened()) { fn(m_series->m_codes->reopenError()); return true; }
  auto end = m_series->count();
  if (rank < m_series->firstOffset() || rank > end || end >= Blk::OffsetMask) {
    fn(m_series->m_codes->error("invalid insertion rank", rank));
    return true;
  }
  Pending pending{};
  if (auto error = prepare(text, pending, rank); !!error) {
    fn(ZuMv(error));
    return true;
  }
  if (!commit(pending)) {
    fn(m_series->m_codes->error("save dictionary entry failed", rank));
    return true;
  }
  return insertCode(rank, pending.code, ZuMv(fn), 0, true);
}

StringSeries::Reader::Reader(const StringSeries *series, Offset first) :
  m_series{series}, m_reader{new Codes::RdrNode{series->m_codes.ptr(), first}} { }

StringSeries::Codes::ReadFn StringSeries::Reader::translate(Fn fn)
{
  return [self = ZmRef(this), fn = ZuMv(fn)](Codes::Reader::Ctrl &, int128_t code) {
    ZuCSpan text;
    if (ZuUnlikely(!self->m_series->decode(code, text))) {
      self->m_reader->fail(
	self->m_series->m_codes->error("unknown dictionary code", self->offset() - 1));
      return false;
    }
    Ctrl ctrl{*self};
    return fn(ctrl, text);
  };
}

void StringSeries::Reader::Ctrl::fn(Fn fn)
{
  Codes::Reader::Ctrl{*reader.physical()}.fn(reader.translate(ZuMv(fn)));
}

void StringSeries::Reader::Ctrl::errorFn(ErrorFn fn)
{
  Codes::Reader::Ctrl{*reader.physical()}.errorFn(ZuMv(fn));
}

void StringSeries::Reader::Ctrl::seekFwd(Offset offset)
{
  Codes::Reader::Ctrl{*reader.physical()}.seekFwd(offset);
}

void StringSeries::Reader::Ctrl::seekRev(Offset offset)
{
  Codes::Reader::Ctrl{*reader.physical()}.seekRev(offset);
}

void StringSeries::Reader::Ctrl::purge()
{
  Codes::Reader::Ctrl{*reader.physical()}.purge();
}

ZmRef<StringSeries::Reader> StringSeries::subscribe(
  Offset first, ReadFn fn, ErrorFn error, CaughtUpFn caughtUp, bool paused) const
{
  ZmAssert(invoked());
  auto end = count();
  if (first > end) first = end;
  ZmRef<Reader> reader = new Reader{this, first};
  reader->physical()->subscribe(
    reader->translate(ZuMv(fn)), ZuMv(error), ZuMv(caughtUp), paused);
  return reader;
}

// A single bounded buffer follows the physical cursor across cold loads.
// Inline completions return to pump() instead of recursively issuing reads.
class StringSeries::Read : public ZmHeap<Read>, public ZmPolymorph {
friend inline ZuStringT<"Zdf.String.Read"> ZmHeapID(Read *);

public:
  Read(ZmRef<Reader> reader, Offset end, ZuSpan<ZuCSpan> dest, ReadDoneFn fn, bool keep) :
    m_reader{ZuMv(reader)}, m_end{end}, m_dest{dest}, m_done{ZuMv(fn)}, m_keep{keep} { }

  void pump() {
    m_pumping = true;
    do {
      auto n = m_dest.length() - m_filled;
      auto keep = m_keep || (n > ReadBatch::Size && m_end - m_reader->offset() > ReadBatch::Size);
      if (n > ReadBatch::Size) n = ReadBatch::Size;
      m_pending = true;
      m_reader->physical()->read({m_codes, n}, m_end,
	ReadDoneFn::mvFn(ZmRef{this}, [](ZmRef<Read> self, ReadResult result) {
	  self->loaded(ZuMv(result));
	}), keep);
    } while (!m_pending && m_done);
    m_pumping = false;
  }

private:
  void loaded(ReadResult result) {
    m_pending = false;
    if (result.type()) { complete(ZuMv(result)); return; }
    auto range = result.p<ReadRange>();
    auto series = m_reader->series();
    for (unsigned i = 0; i < range.filled; ++i) {
      if (ZuUnlikely(!series->decode(m_codes[i], m_dest[m_filled + i]))) {
	auto at = range.next - range.filled + i;
	complete(series->m_codes->error("unknown dictionary code", at));
	return;
      }
    }
    m_filled += range.filled;
    if (!range.filled || m_filled == m_dest.length() || range.next >= m_end) {
      complete(ReadRange{m_filled, range.next});
      return;
    }
    if (!m_pumping) pump();
  }

  void complete(ReadResult result) {
    if ((!m_keep || result.type()) && !m_reader->stopped()) m_reader->stop();
    auto fn = ZuMv(m_done);
    fn(ZuMv(result));
  }

private:
  ZmRef<Reader>		m_reader;
  Offset		m_end;
  ZuSpan<ZuCSpan>	m_dest;
  ReadDoneFn		m_done;
  Offset		m_filled = 0;
  bool			m_keep;
  bool			m_pumping = false;
  bool			m_pending = false;
  int128_t		m_codes[ReadBatch::Size];
};

void StringSeries::read(
  Offset first, ZuSpan<ZuCSpan> dest, ReadDoneFn done, ZmRef<Reader> *cursor) const
{
  ZmAssert(invoked());
  if (!opened()) { done(m_codes->reopenError()); return; }
  if (m_codes->editing() || m_codes->frameEditing()) {
    done(m_codes->error("series edit in progress", first));
    return;
  }
  auto end = count();
  if (first == MaxOffset) first = end;
  if (!dest.length() || first >= end) { done(ReadRange{0, first}); return; }
  ZmRef<Reader> reader;
  if (cursor && *cursor && (*cursor)->series() == this &&
      (*cursor)->reading() && (*cursor)->offset() == first) {
    reader = *cursor;
  } else {
    if (cursor && *cursor) (*cursor)->stop();
    reader = new Reader{this, first};
    if (cursor) *cursor = reader;
  }
  ZmRef<Read> read = new Read{ZuMv(reader), end, dest, ZuMv(done), bool(cursor)};
  read->pump();
}

} // namespace Zdf
