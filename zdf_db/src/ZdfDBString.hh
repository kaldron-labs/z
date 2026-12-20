//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Dictionary-compressed string series

#ifndef ZdfDBString_HH
#define ZdfDBString_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <zof/ZuSpan.hh>

#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>

#include <zof/ZdfDBTypes.hh>
#include <zof/ZdfDBSchema.hh>
#include <zof/ZdfDBColumn.hh>

namespace ZdfDB {

using namespace Zdf;

// Codes are meaningful only within this series. Keep the integer series and
// every handle that can write or search its codes private.
class ZdfDBAPI SymColumn : public ZmHeap<SymColumn>, public ZmObject {
friend Store;
friend Table;
friend TblWriter;
friend ReadJoin;
friend inline ZuStringT<"ZdfDB.SymColumn"> ZmHeapID(SymColumn *);

  using Codes = Column<IntDecoder>;
  class Read;
  struct Dictionary;
  struct Physical;

public:
  using Value = ZuCSpan;
  using ReadDoneFn = Codes::ReadDoneFn;
  using LocateFn = Codes::LocateFn;
  static constexpr ColType::T Type = ColType::Sym;
  enum { Direct = Codes::Direct };

  ~SymColumn();

private:
  struct Pending {
    int128_t			  code;
    ZuCSpan			  text;
    DictString			  owned;
  };

public:
  class ZdfDBAPI Writer : public ZmHeap<Writer>, public ZmObject {
  friend SymColumn;
  friend TblWriter;
  friend inline ZuStringT<"ZdfDB.Sym.Writer"> ZmHeapID(Writer *);

    Writer(SymColumn *series, ZmRef<Codes::Writer> writer) :
      m_series{series}, m_writer{ZuMv(writer)} { }

  public:
    using Value = ZuCSpan;
    SymColumn *column() const { return m_writer->column() ? m_series.ptr() : nullptr; }
    Offset offset() const { return m_writer->offset(); }
    bool failed() const { return m_writer->failed(); }
    bool write(ZuCSpan);
    bool insertAt(Offset, ZuCSpan, LocateFn);
    void stop(StopFn fn = {}) { m_writer->stop(m_series->retain(ZuMv(fn))); }

  private:
    Codes::Writer *physical() const { return m_writer; }
    Event prepare(ZuCSpan, Pending &, Offset);
    bool commit(Pending &);
    bool writeCode(int128_t code) {
      ZmRef<Writer> hold{this};
      return m_writer->write(code);
    }
    bool insertCode(Offset rank, int128_t code, LocateFn fn, Offset gap) {
      return m_writer->insertAt_(rank, code, ZuMv(fn), gap);
    }

    ZmRef<SymColumn>		  m_series;
    ZmRef<Codes::Writer>	  m_writer;
  };
  using WriteFn = ZmFn<void(ZmRef<Writer>), ZmFnHeapID<"ZdfDB.Sym.WriteFn">>;

  class ZdfDBAPI Reader : public ZmHeap<Reader>, public ZmObject {
  friend SymColumn;
  friend Read;
  friend inline ZuStringT<"ZdfDB.Sym.Reader"> ZmHeapID(Reader *);

    Reader(const SymColumn *, Offset);

  public:
    using Value = ZuCSpan;
    struct Ctrl {
      Reader			    &reader;
      using Fn = ZmFn<bool(Ctrl &, ZuCSpan), ZmFnHeapID<"ZdfDB.Sym.ReadFn">>;

      auto ref() const { return ZmRef<Reader>{&reader}; }
      void fn(Fn);
      void errorFn(ErrorFn);
      void seekFwd(Offset);
      void seekRev(Offset);
      void pause() { reader.pause(); }
      Offset stop(StopFn fn = {}) { return reader.stop(ZuMv(fn)); }
      void purge();
    };
    using Fn = Ctrl::Fn;

    const SymColumn *column() const { return m_series; }
    bool paused() const { return m_reader->paused(); }
    bool stopped() const { return m_reader->stopped(); }
    bool reading() const { return m_reader->reading(); }
    bool live() const { return m_reader->live(); }
    bool failed() const { return m_reader->failed(); }
    Offset offset() const { return m_reader->offset(); }
    void pause() { m_reader->pause(); }
    void resume() { m_reader->resume(); }
    Offset stop(StopFn fn = {}) { return m_reader->stop(m_series->retain(ZuMv(fn))); }

  private:
    Codes::ReadFn translate(Fn);
    Codes::Reader *physical() const { return m_reader; }

    ZmRef<const SymColumn>	  m_series;
    ZmRef<Codes::Reader>	  m_reader;
  };
  using ReadFn = Reader::Fn;

  Store *store() const { return m_codes->store(); }
  bool opened() const { return m_codes->opened(); }
  unsigned shard() const { return m_codes->shard(); }
  ColID id() const { return m_codes->id(); }
  const IDString &name() const { return m_codes->name(); }
  BlkOffset head() const { return m_codes->head(); }
  BlkOffset blkCount() const { return m_codes->blkCount(); }
  Offset firstOffset() const { return m_codes->firstOffset(); }
  Offset count() const { return m_codes->count(); }
  Offset inserted() const { return m_codes->inserted(); }
  bool editing() const { return m_codes->editing(); }
  uint64_t length() const { return m_codes->length(); }
  unsigned dictEntries() const { ZmAssert(invoked()); return m_views.length(); }
  uint64_t dictBytes() const { ZmAssert(invoked()); return m_bytes; }

  template <typename ...Args> void run(Args &&...args) const {
    m_codes->run(ZuFwd<Args>(args)...);
  }
  template <typename ...Args> void invoke(Args &&...args) const {
    m_codes->invoke(ZuFwd<Args>(args)...);
  }
  bool invoked() const;

  bool write(WriteFn, ErrorFn);
  void stopWriting(StopFn fn = {}) { m_codes->stopWriting(retain(ZuMv(fn))); }

  // Copy text needed beyond the completion callback before returning from it.
  void read(
    Offset, ZuSpan<ZuCSpan>, ReadDoneFn, ZmRef<Reader> *cursor = nullptr) const;
  template <bool Paused = false>
  ZmRef<Reader> seek(
    Offset offset, ReadFn fn, ErrorFn error = {}, CaughtUpFn caughtUp = {}) const
  {
    return subscribe(offset, ZuMv(fn), ZuMv(error), ZuMv(caughtUp), Paused);
  }
  template <typename Receiver>
  ZmRef<Reader> follow(Offset first, Receiver receiver) const {
    using State = ReceiverState<Receiver>;
    ZmRef<State> state = new State{ZuMv(receiver)};
    CaughtUpFn caughtUp;
    if constexpr (Codes::HasCaughtUp<Receiver>{})
      caughtUp = CaughtUpFn{state, [](State *state) { state->receiver.caughtUp(); }};
    return subscribe(first, ReadFn{state, [](State *state, Reader::Ctrl &ctrl, ZuCSpan text) {
      state->receiver.value(ctrl, text);
      return true;
    }}, ErrorFn{state, [](State *state, Event e) { state->receiver.error(ZuMv(e)); }},
      ZuMv(caughtUp), false);
  }
  void stopReading() { m_codes->stopReading(); }

private:
  template <typename Receiver>
  struct ReceiverState : public ZmHeap<ReceiverState<Receiver>>, public ZmPolymorph {
  friend inline ZuStringT<"ZdfDB.Sym.Receiver"> ZmHeapID(ReceiverState *);

    Receiver			  receiver;

    explicit ReceiverState(Receiver r) : receiver{ZuMv(r)} { }
  };

  using OpenFn = ZmFn<void(ZmRef<SymColumn>), ZmFnHeapID<"ZdfDB.Store.OpenColumnFn">>;

  SymColumn(Store *, ZdbRowRef<DB::Column>);
  void open(OpenFn, bool create = false);
  void load(OpenFn);
  StopFn retain(StopFn) const;
  Event check(uint64_t length, Offset) const;
  bool loadEntry(uint32_t, ZuCSpan);
  ZuCSpan publish(DictString);
  bool decode(int128_t, ZuCSpan &) const;
  ZmRef<Reader> subscribe(Offset, ReadFn, ErrorFn, CaughtUpFn, bool) const;
  ZmRef<Writer> claimWriter(ErrorFn);
  void prepareWriter(ZmRef<Writer>, WriteFn, ErrorFn);
  void tableOwner(Table *owner, ColIndex index = NoCol) {
    m_codes->tableOwner(owner, index);
  }
  void afterEdit(StopFn fn) const { m_codes->afterEdit(ZuMv(fn)); }
  void invalidate() { m_codes->invalidate(); }
  void failUsers(const Event &event) { m_codes->failUsers(event); }

  using Views = ZtArray<ZuCSpan, ZtArrayHeapID<"ZdfDB.Dict.Views">>;

  ZmRef<Codes>			m_codes;
  ZmRef<Dictionary>		m_entries;
  Views				m_views; // borrows stable node text, destroyed before m_entries
  uint64_t			m_bytes = 0;
};

} // namespace ZdfDB

#endif /* ZdfDBString_HH */
