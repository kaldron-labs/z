//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdash_measurements_HH
#define zdash_measurements_HH

namespace GtkTree {

using Telemetry::hasValue;

struct BrowserFields {
  enum {
    None, Identity, Health, TID, CPU,
    Allocated, Fallback, Peak, Size, Alignment, Partition, Sharded,
    State, ThreadsN, Up, Down, Failed, Links, Count, Load, Resizes, Misses,
    Tables, RowsN, Footprint, Basis, DiskGrowth, MissRate,
    HeapGrowth, Activity, EntryGrowth, IndexID, Owner, Unit, Level, Backlog, DrainUnit,
    Drain, Full, FullRate, RxCalls, RxBytes, TxCalls, TxBytes, Calls, Bytes,
    CallRate, ByteRate, LL, Priority, RxConfigured, TxConfigured, RxRange, TxRange,
    Protocol, CacheLoads, HitRate, CapacityUnit, NColumns
  };
  enum { ThreadAccent = 8, QueueAccent, DBAccent };

  struct Column {
    const char *label;
    bool numeric;
    const char *field;
  };
  static constexpr Column Columns[NColumns]{
    {"", false}, {"ID", false, "id"}, {"RAG", false, "rag"}, {"TID", true}, {"CPU", true},
    {"Allocated", true, "allocated"}, {"Fallback allocations", true, "fallbackAllocations"},
    {"Global peak", true, "globalPeak"},
    {"Size", true}, {"Alignment", true}, {"Partition", true}, {"Sharded", false},
    {"State", false}, {"Threads", true}, {"Up", true}, {"Down", true},
    {"Failed", true}, {"Links", true}, {"Count", true, "count"}, {"Load", true},
    {"Resizes", true, "resizes"}, {"Cache misses", true}, {"Tables", true},
    {"Rows", true}, {"Footprint", true}, {"Basis", false},
    {"Growth (B/s)", true, "growthRate"}, {"Misses/s", true, "missRate"},
    {"Blocks/s", true, "blockRate"}, {"Allocations/s", true, "allocationRate"},
    {"Entries/s", true, "entryRate"}, {"Index", true},
    {"Owner", false, "owner"}, {"Depth unit", false}, {"Level", true, "level"},
    {"Depth change/s", true, "depthChangeRate"}, {"Drain unit", false},
    {"Drain/s", true, "drainRate"}, {"Full", true}, {"Full/s", true, "fullRate"},
    {"Rx calls", true}, {"Rx bytes", true}, {"Tx calls", true}, {"Tx bytes", true},
    {"Calls", true, "calls"}, {"Bytes", true, "bytes"},
    {"Calls/s", true, "callRate"}, {"Bytes/s", true, "byteRate"},
    {"Low latency", false}, {"Priority", true}, {"Configured Rx", true},
    {"Configured Tx", true}, {"Effective Rx", false, "rxBufRange"},
    {"Effective Tx", false, "txBufRange"},
    {"Protocol", false}, {"Cache loads", true}, {"Hit rate", true},
    {"Capacity unit", false}
  };

  struct Value {
    ValueString text;
    uint64_t number = 0;
    double fraction = 0;
    bool valid = false;
    bool fractional = false;
    bool percent = false;
    bool bytes = false;

    void str(ZuCSpan s) { if (s) { text << s; valid = true; } }
    template <typename T> void uint(T u) {
      if (!hasValue(u)) return;
      number = u;
      valid = true;
    }
    template <typename T> void sum(T a, T b) {
      if (hasValue(a) && hasValue(b)) uint(a + b);
    }
    void rate(double d) {
      if (!isfinite(d)) return;
      valid = fractional = true;
      fraction = d;
    }
    void ratio(double d) { rate(d); percent = true; }
    void footprint(uint64_t u) { uint(u); bytes = true; }
    int cmp(const Value &other, bool descending) const {
      if (valid != other.valid) return valid ? -1 : 1;
      if (!valid) return 0;
      int order;
      if (text || other.text) order = text.cmp(other.text);
      else if (fractional)
	order = (fraction > other.fraction) - (fraction < other.fraction);
      else order = (number > other.number) - (number < other.number);
      return descending ? -order : order;
    }
    void format(unsigned field) {
      if (!valid || text) return;
      if (fractional) {
	text << ZuBoxed(percent ? fraction * 100 : fraction).fmt<ZuFmt::FP<2>>();
	if (percent) text << '%';
      } else if (bytes && number >= 1024) {
	static const char *const units[]{" KiB", " MiB", " GiB", " TiB", " PiB", " EiB"};
	double scaled = double(number) / 1024;
	unsigned unit = 0;
	while (scaled >= 1024 && unit + 1 < sizeof(units) / sizeof(*units)) {
	  scaled /= 1024;
	  ++unit;
	}
	text << ZuBoxed(scaled).fmt<ZuFmt::FP<2>>() << units[unit];
      } else if (field == TID) text << ZuBoxed(number);
      else {
	text << ZuBoxed(number).fmt<ZtFmt::Comma<>>();
	if (bytes) text << " B";
      }
    }
  };

  static int accent(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) -> int {
      using T = ZuDecay<decltype(*ptr)>;
      if constexpr (ZuTypeIn<T, ZuTypeList<Heap, HeapParent, HeapIDParent>>{}) return 4;
      if constexpr (ZuTypeIn<T, ZuTypeList<HashTbl, HashTblParent, HashGroup>>{}) return 5;
      if constexpr (ZuTypeIn<T, ZuTypeList<Mx, MxParent>>{}) return 6;
      if constexpr (ZuTypeIn<T, ZuTypeList<Thread, ThreadParent>>{}) return ThreadAccent;
      if constexpr (ZuTypeIn<T, ZuTypeList<Queue, QueueParent>>{}) return QueueAccent;
      if constexpr (ZuTypeIn<T, ZuTypeList<DB, DBParent, DBHost, DBHostParent,
	  DBTable, DBTableParent>>{}) return DBAccent;
      if constexpr (ZuTypeIn<T, ZuTypeList<Engine, EngineParent, Link, Pool, PoolParent>>{})
	return 7;
      return 0;
    });
  }

  static int ownerAccent(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) -> int {
      if constexpr (ZuIsSame<ZuDecay<decltype(*ptr)>, Queue>{}) {
	switch (ptr->item->value.ownerKind) {
	  case Ztc::QueueOwnerKind::Multiplexer: return 6;
	  case Ztc::QueueOwnerKind::Link: case Ztc::QueueOwnerKind::Pool: return 7;
	  default: break;
	}
      }
      return 0;
    });
  }

  static bool zombie(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) {
      using T = ZuDecay<decltype(*ptr)>;
      if constexpr (ZuTypeIn<T, RowTypes>{}) return ptr->item->zombie;
      return false;
    });
  }

  static int severity(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch(
      [](auto, auto ptr) -> int { return ptr->rag(); });
  }

  static const char *queueUnitName(int unit) {
    switch (unit) {
      case Ztc::QueueUnit::Count: return "items";
      case Ztc::QueueUnit::Bytes: return "bytes";
      case Ztc::QueueUnit::Packets: return "packets";
      case Ztc::QueueUnit::Buffers: return "buffers";
      case Ztc::QueueUnit::Tasks: return "tasks";
      default: return nullptr;
    }
  }

  static Value value(GtkTreeIter &iter, unsigned column) {
    Value v;
    reinterpret_cast<Iter *>(&iter)->cdispatch([column, &v](auto, auto ptr) {
      using T = ZuDecay<decltype(*ptr)>;
      if (column == Identity) {
	if constexpr (ZuIsSame<T, App>{}) {
	  ptr->template printKey<0>(v.text);
	  v.text << "  ·  ";
	  ptr->template printKey<1>(v.text);
	} else if constexpr (ZuIsSame<T, Thread>{}) {
	  auto &d = ptr->item->value;
	  ZuCSpan name{d.name};
	  ZuCSpan suffix{":timer"};
	  // The scheduler's default name includes its host-qualified ID. The
	  // publisher already supplies that context and Details retains the name.
	  if (!d.sid && name.length() > suffix.length() &&
	      ZuCSpan{name.data() + name.length() - suffix.length(), suffix.length()} == suffix)
	    v.text << gettext("timer");
	  else v.text << name;
	} else if constexpr (ZuIsSame<T, Link>{} || ZuIsSame<T, Pool>{} ||
	    ZuIsSame<T, Queue>{} || ZuIsSame<T, DBHost>{} || ZuIsSame<T, DBTable>{})
	  v.text << ptr->item->value.id;
	else if constexpr (ZuIsSame<T, Engine>{}) v.text << ptr->item->value.id;
	else if constexpr (ZuIsSame<T, HeapParent>{}) v.text << gettext("Heaps");
	else if constexpr (ZuIsSame<T, ThreadParent>{}) v.text << gettext("Threads");
	else if constexpr (ZuIsSame<T, HashTblParent>{}) v.text << gettext("Hash tables");
	else if constexpr (ZuIsSame<T, MxParent>{}) v.text << gettext("Multiplexers");
	else if constexpr (ZuIsSame<T, QueueParent>{}) v.text << gettext("Queues");
	else if constexpr (ZuIsSame<T, PoolParent>{}) v.text << gettext("Pools");
	else if constexpr (ZuIsSame<T, EngineParent>{}) v.text << gettext("Engines");
	else if constexpr (ZuIsSame<T, DBParent>{}) v.text << gettext("Databases");
	else if constexpr (ZuIsSame<T, DBTableParent>{}) v.text << gettext("Tables");
	else if constexpr (ZuIsSame<T, DBHostParent>{}) v.text << gettext("Hosts");
	else if constexpr (ZuIsSame<T, HashTbl>{}) {
	  auto addr = ptr->item->value.addr;
	  if (hasValue(addr)) v.text << ZuBoxed(addr).template fmt<ZuFmt::Hex<>>();
	} else ptr->template printKey<0>(v.text);
	v.valid = bool(v.text);
	return;
      }
      if constexpr (ZuIsSame<T, HeapIDParent>{}) {
	if (!ptr->complete) return;
	if (column == Allocated) v.uint(ptr->allocated);
	else if (column == Fallback) v.uint(ptr->fallback);
	else if (column == Peak) v.uint(ptr->peak);
	else if (column == HeapGrowth) v.rate(ptr->growth.perSec);
	else if (column == Activity) v.rate(ptr->activity.perSec);
      } else if constexpr (ZuIsSame<T, HashGroup>{}) {
	if (!ptr->complete) return;
	if (column == Count && ptr->hasCount) v.uint(ptr->count);
	else if (column == EntryGrowth) v.rate(ptr->growth);
	else if (column == Resizes) v.uint(ptr->resizes);
      } else if constexpr (ZuTypeIn<T, RowTypes>{}) {
	auto &d = ptr->item->value;
	if constexpr (ZuIsSame<T, Thread>{}) {
	  if (column == TID) v.uint(d.tid);
	  else if (column == CPU) v.ratio(d.cpuUsage);
	  else if (column == Partition) v.uint(d.partition);
	} else if constexpr (ZuIsSame<T, Heap>{}) {
	  if (column == Allocated) v.uint(d.allocated());
	  else if (column == Size) v.uint(d.size);
	  else if (column == Alignment) v.uint(d.alignment);
	  else if (column == Partition) v.uint(d.partition);
	  else if (column == Sharded) v.str(d.sharded ? "true" : "false");
	} else if constexpr (ZuIsSame<T, Mx>{}) {
	  if (column == State) v.str(Ztc::HubState::name(d.state));
	  else if (column == ThreadsN) v.uint(d.nThreads);
	  else if (column == LL) v.str(d.ll ? "true" : "false");
	  else if (column == Priority) v.uint(d.priority);
	  else if (column == Partition) v.uint(d.partition);
	  else if (column == RxConfigured || column == TxConfigured) {
	    auto size = column == RxConfigured ? d.rxBufSize : d.txBufSize;
	    if (!hasValue(size)) return;
	    if (!size) v.str("OS default");
	    else {
	      v.valid = true;
	      v.text << ZuBoxed(size).template fmt<ZtFmt::Comma<>>() << " B";
	    }
	  } else if (column == RxRange || column == TxRange) {
	    auto min = column == RxRange ? d.rxBufMin : d.txBufMin;
	    auto max = column == RxRange ? d.rxBufMax : d.txBufMax;
	    if (hasValue(min) && hasValue(max)) {
	      v.text << ZuBoxed(min).template fmt<ZtFmt::Comma<>>();
	      if (max != min) v.text << "–" << ZuBoxed(max).template fmt<ZtFmt::Comma<>>();
	      v.text << " B";
	      v.valid = true;
	    }
	  }
	} else if constexpr (ZuIsSame<T, Engine>{}) {
	  if (column == State) v.str(Ztc::HubState::name(d.state));
	  else if (column == Protocol) v.str(Ztc::LinkType::name(d.linkType));
	  else if (column == Up) v.uint(d.up);
	  else if (column == Down) v.uint(d.down);
	  else if (column == Failed) v.uint(d.failed);
	  else if (column == Links) v.uint(d.nLinks);
	} else if constexpr (ZuIsSame<T, Link>{}) {
	  if (column == State) v.str(Ztc::LinkState::name(d.state));
	  else if (d.trafficMeasured) {
	    if (column == RxCalls) v.uint(d.rxCalls);
	    else if (column == RxBytes) v.uint(d.rxBytes);
	    else if (column == TxCalls) v.uint(d.txCalls);
	    else if (column == TxBytes) v.uint(d.txBytes);
	    else if (column == Calls) v.sum(d.rxCalls, d.txCalls);
	    else if (column == Bytes) v.sum(d.rxBytes, d.txBytes);
	    else if (column == CallRate)
	      v.rate(ptr->item->rates[0].perSec + ptr->item->rates[2].perSec);
	    else if (column == ByteRate)
	      v.rate(ptr->item->rates[1].perSec + ptr->item->rates[3].perSec);
	  }
	} else if constexpr (ZuIsSame<T, Pool>{}) {
	  if (column == State) v.str(Ztc::PoolState::name(d.state));
	} else if constexpr (ZuIsSame<T, HashTbl>{}) {
	  if (column == Count) v.uint(d.count);
	  else if (column == Load) v.ratio(d.effLoadFactor);
	  else if (column == Resizes) v.uint(d.resized);
	  else if (column == IndexID && d.logicalID) v.uint(d.indexID);
	} else if constexpr (ZuIsSame<T, Queue>{}) {
	  if (column == Count && (d.occupancyUnit || d.count)) v.uint(d.count);
	  else if (column == Owner) {
	    if (d.ownerProtocol >= 0) v.text << Ztc::LinkType::name(d.ownerProtocol) << ' ';
	    if (d.ownerEngineID) v.text << d.ownerEngineID << " / ";
	    v.text << (d.ownerObjectID ? d.ownerObjectID : d.ownerID);
	    v.valid = bool(v.text);
	  } else if (column == Unit) v.str(queueUnitName(d.occupancyUnit));
	  else if (column == CapacityUnit) v.str(queueUnitName(d.capacityUnit));
	  else if (column == DrainUnit) v.str(queueUnitName(d.departureUnit));
	  else if (column == Level && d.size && hasValue(d.size) && hasValue(d.count) &&
	      d.occupancyUnit && hasValue(d.occupancyUnit) &&
	      d.occupancyUnit == d.capacityUnit) v.ratio(double(d.count) / d.size);
	  else if (column == Backlog) v.rate(ptr->item->rates[0].perSec);
	  else if (column == Drain) v.rate(ptr->item->rates[1].perSec);
	  else if (column == Full && d.fullMeasured) v.uint(d.full);
	  else if (column == FullRate) v.rate(ptr->item->rates[2].perSec);
	} else if constexpr (ZuIsSame<T, DB>{}) {
	  bool sized = d.sizeBasis && hasValue(d.sizeBasis);
	  if (column == State) v.str(Ztc::DBHostState::name(d.state));
	  else if (column == Tables) v.uint(d.nTables);
	  else if (column == RowsN) v.uint(d.nRows);
	  else if (column == Footprint && sized) v.footprint(d.sizeBytes);
	  else if (column == Basis && sized)
	    v.str(d.sizeBasis == 1 ? "Disk" : "Memory");
	  else if (column == DiskGrowth && sized) v.rate(ptr->item->rates[0].perSec);
	} else if constexpr (ZuIsSame<T, DBTable>{}) {
	  if (column == Count) v.uint(d.count);
	  else if (column == CacheLoads) v.uint(d.cacheLoads);
	  else if (column == Misses) v.uint(d.cacheMisses);
	  else if (column == HitRate && hasValue(d.cacheLoads) && hasValue(d.cacheMisses) &&
	      (d.cacheLoads || d.cacheMisses)) {
	    double loads = d.cacheLoads;
	    v.ratio(loads/(loads + double(d.cacheMisses)));
	  } else if (column == MissRate) v.rate(ptr->item->rates[0].perSec);
	}
      }
    });
    return v;
  }

  static unsigned detail(GtkTreeIter &iter, ZuCSpan field, unsigned index,
      const char *&label, ValueString &text, bool &numeric) {
    auto extras = reinterpret_cast<Iter *>(&iter)->cdispatch(
	[field](auto, auto ptr) -> ZuSpan<const unsigned> {
      using T = ZuDecay<decltype(*ptr)>;
      if (field) return {};
      if constexpr (ZuIsSame<T, HeapIDParent>{}) {
	static constexpr unsigned c[]{
	  Identity, Allocated, HeapGrowth, Activity, Fallback, Peak, Health};
	return c;
      } else if constexpr (ZuIsSame<T, HashGroup>{}) {
	static constexpr unsigned c[]{Identity, Count, EntryGrowth, Resizes, Health};
	return c;
      } else if constexpr (ZuIsSame<T, Queue>{}) {
	static constexpr unsigned c[]{Owner, Level, Backlog, Drain, FullRate};
	return c;
      } else if constexpr (ZuIsSame<T, Mx>{}) {
	static constexpr unsigned c[]{RxRange, TxRange};
	return c;
      } else if constexpr (ZuIsSame<T, Link>{}) {
	static constexpr unsigned c[]{Calls, Bytes, CallRate, ByteRate};
	return c;
      } else if constexpr (ZuIsSame<T, DB>{}) {
	static constexpr unsigned c[]{DiskGrowth};
	return c;
      } else if constexpr (ZuIsSame<T, DBTable>{}) {
	static constexpr unsigned c[]{MissRate};
	return c;
      }
      return {};
    });
    unsigned id = None;
    if (field) {
      id = reinterpret_cast<Iter *>(&iter)->cdispatch(
	  [field](auto, auto ptr) -> unsigned {
	using T = ZuDecay<decltype(*ptr)>;
	if constexpr (ZuIsSame<T, Thread>{}) {
	  if (field == "cpuUsage") return CPU;
	  if (field == "tid") return TID;
	} else if constexpr (ZuIsSame<T, Mx>{}) {
	  if (field == "rxBufSize") return RxConfigured;
	  if (field == "txBufSize") return TxConfigured;
	  if (field == "ll") return LL;
	} else if constexpr (ZuIsSame<T, Queue>{}) {
	  if (field == "count") return Count;
	  if (field == "full") return Full;
	  if (field == "occupancyUnit") return Unit;
	  if (field == "capacityUnit") return CapacityUnit;
	  if (field == "departureUnit") return DrainUnit;
	} else if constexpr (ZuIsSame<T, Link>{}) {
	  if (field == "rxCalls") return RxCalls;
	  if (field == "rxBytes") return RxBytes;
	  if (field == "txCalls") return TxCalls;
	  if (field == "txBytes") return TxBytes;
	} else if constexpr (ZuIsSame<T, DB>{}) {
	  if (field == "sizeBytes") return Footprint;
	  if (field == "sizeBasis") return Basis;
	}
	return None;
      });
      if (!id) return 0;
    } else {
      if (index >= extras.length()) return extras.length();
      id = extras[index];
    }
    if (!field) label = Columns[id].field;
    numeric = Columns[id].numeric;
    if (id == Health) text << healthName(severity(iter));
    else {
      auto v = value(iter, id);
      v.format(id);
      text << v.text;
    }
    return 1;
  }

  static ZuSpan<const unsigned> columns(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch(
	[](auto, auto ptr) -> ZuSpan<const unsigned> {
      using T = ZuDecay<decltype(*ptr)>;
      if constexpr (ZuIsSame<T, ThreadParent>{}) {
	static constexpr unsigned c[]{Identity, TID, CPU};
	return c;
      } else if constexpr (ZuIsSame<T, HeapParent>{}) {
	static constexpr unsigned c[]{
	  Identity, Allocated, HeapGrowth, Activity, Fallback, Peak};
	return c;
      } else if constexpr (ZuIsSame<T, HeapIDParent>{}) {
	static constexpr unsigned c[]{Partition, Size, Alignment, Sharded, Allocated};
	return c;
      } else if constexpr (ZuIsSame<T, HashTblParent>{}) {
	static constexpr unsigned c[]{Identity, Count, EntryGrowth, Resizes};
	return c;
      } else if constexpr (ZuIsSame<T, HashGroup>{}) {
	static constexpr unsigned c[]{Identity, IndexID, Count, Load, Resizes};
	return c;
      } else if constexpr (ZuIsSame<T, MxParent>{}) {
	static constexpr unsigned c[]{Identity, State, ThreadsN};
	return c;
      } else if constexpr (ZuIsSame<T, QueueParent>{}) {
	static constexpr unsigned c[]{
	  Identity, Owner, Unit, Count, Level, Backlog, Drain, DrainUnit, Full, FullRate};
	return c;
      } else if constexpr (ZuIsSame<T, EngineParent>{}) {
	static constexpr unsigned c[]{Identity, Protocol, State, Up, Down, Failed, Links};
	return c;
      } else if constexpr (ZuIsSame<T, Engine>{}) {
	static constexpr unsigned c[]{
	  Identity, State, RxCalls, RxBytes, TxCalls, TxBytes, Calls, Bytes, CallRate, ByteRate};
	return c;
      } else if constexpr (ZuIsSame<T, PoolParent>{}) {
	static constexpr unsigned c[]{Identity, State};
	return c;
      } else if constexpr (ZuIsSame<T, DBParent>{}) {
	static constexpr unsigned c[]{
	  Identity, State, Tables, RowsN, Footprint, Basis, DiskGrowth};
	return c;
      } else if constexpr (ZuIsSame<T, DBTableParent>{}) {
	static constexpr unsigned c[]{Identity, Count, CacheLoads, Misses, HitRate, MissRate};
	return c;
      } else {
	static constexpr unsigned c[]{Identity};
	return c;
      }
    });
  }

  static const char *healthName(int rag) {
    switch (rag) {
      case Ztc::RAG::Red: return "Red";
      case Ztc::RAG::Amber: return "Amber";
      case Ztc::RAG::Green: return "Green";
      default: return "Off";
    }
  }

};

} // GtkTree

#endif
