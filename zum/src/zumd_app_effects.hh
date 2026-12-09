//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_app_effects_HH
#define zumd_app_effects_HH

#include "zumd_app_tbl.hh"
#include <zof/zumd_db.hh>

namespace Zum {

// Common row effects, executed as steps of the caller's native saga.
template <bool Fwd, bool Insert, typename Def, typename Table>
void recordPut(Def *def, Table *table, SagaFn complete)
{
  auto apply = [def, table, complete = ZuMv(complete)](bool ok) mutable {
    if (!ok) { complete(false); return; }
    if (bool(def->before.version) == Insert) {
      def->skip(ZuMv(complete)); return;
    }
    table->run(0, [def, table, complete = ZuMv(complete)]() mutable {
      using Record = Table::T;
      ZuStructKeyT<Record, 0> key{ZuStructKey<0>(def->before)};
      if constexpr (Insert && Fwd) {
	ZdbRowRef<Record> row = new ZdbRow<Record>{table, ZdbShard{0}};
	def->insert(table, ZuMv(row), ZuMv(complete),
	  [def](ZdbRow<Record> *row, SagaFn &&complete) mutable {
	    new (row->ptr()) Record{def->result()};
	    row->data().owner = def->id();
	    complete(row->commit());
	  });
      } else if constexpr (Insert) {
	def->template findDel<0>(table, 0, key, ZuMv(complete),
	  [](ZdbRow<Record> *row, SagaFn &&complete) mutable {
	    complete(!row || row->commit());
	  });
      } else {
	def->template findUpd<0>(table, 0, ZuMv(key), ZuMv(complete),
	  [def](ZdbRow<Record> *row, SagaFn &&complete) mutable {
	    if (!row) { def->setError(404); complete(!Fwd); return; }
	    if constexpr (Fwd) {
	      if (auto code = def->recordError(row->data())) {
		def->setError(code); complete(false); return;
	      }
	      row->data() = def->result();
	      row->data().owner = def->id();
	    } else row->data() = def->before;
	    complete(row->commit());
	  });
      }
    });
  };
  if constexpr (Fwd && Insert) def->validate(ZuMv(apply));
  else apply(true);
}

template <bool Fwd, typename Def, typename Table>
void recordEdit(Def *def, Table *table, SagaFn complete)
{
  if constexpr (!Fwd)
    if (def->unchanged()) { def->skip(ZuMv(complete)); return; }
  table->run(0, [def, table, complete = ZuMv(complete)]() mutable {
    ZuStructKeyT<typename Table::T, 0> key{ZuStructKey<0>(def->before)};
    table->template find<0>(0, ZuMv(key),
      [def, table, complete = ZuMv(complete)](ZdbRowRef<typename Table::T> row) mutable {
	if (!row) { def->setError(404); complete(!Fwd); return; }
	if (def->unchanged()) {
	  auto error = def->recordError(row->data());
	  def->setError(error);
	  if (error) complete(false);
	  else def->skip(ZuMv(complete));
	  return;
	}
	def->update(table, ZuMv(row), ZuMv(complete),
	  [def](ZdbRow<typename Table::T> *row, SagaFn &&complete) mutable {
	    if (!row) { complete(!Fwd); return; }
	    if constexpr (Fwd) {
	      if (auto code = def->recordError(row->data())) {
		def->setError(code); complete(false); return;
	      }
	      if (def->stateOnly) row->data().state = def->state;
	      else def->edit(row->data());
	      row->data().version = def->before.version + 1;
	      row->data().updated = def->updated;
	      row->data().owner = def->id();
	    } else row->data() = def->before;
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd, typename Def>
void appEditStart(Def *def, SagaFn complete)
{
  if constexpr (!Fwd)
    if (def->unchanged()) { def->skip(ZuMv(complete)); return; }
  auto table = def->db()->apps;
  table->run(0, [def, table, complete = ZuMv(complete)]() mutable {
    table->template find<0>(0, ZuFwdTuple(def->app.id),
      [def, table, complete = ZuMv(complete)](ZdbRowRef<App> row) mutable {
	if (!row) { def->setError(404); complete(!Fwd); return; }
	if (def->unchanged()) {
	  auto error = def->appError(row->data());
	  def->setError(error);
	  if (error) complete(false);
	  else def->skip(ZuMv(complete));
	  return;
	}
	def->update(table, ZuMv(row), ZuMv(complete),
	  [def](ZdbRow<App> *row, SagaFn &&complete) mutable {
	    if (!row) { complete(!Fwd); return; }
	    if constexpr (Fwd) {
	      if (auto code = def->appError(row->data())) {
		def->setError(code); complete(false); return;
	      }
	    }
	    row->data().owner = Fwd ? def->id() : uint128_t{0};
	    complete(row->commit());
	  });
      });
  });
}

template <bool Fwd, typename Def, typename Table>
void appEditRelease(Def *def, Table *table, SagaFn complete)
{
  if (def->unchanged()) { def->skip(ZuMv(complete)); return; }
  table->run(0, [def, table, complete = ZuMv(complete)]() mutable {
    ZuStructKeyT<typename Table::T, 0> key{ZuStructKey<0>(def->before)};
    def->template findUpd<0>(table, 0,
      ZuMv(key), ZuMv(complete),
      [def](ZdbRow<typename Table::T> *row, SagaFn &&complete) mutable {
	if (!row) { complete(!Fwd); return; }
	row->data().owner = Fwd ? uint128_t{0} : def->id();
	complete(row->commit());
      });
  });
}

template <bool Fwd>
void appEditPublish(ZdbAnySaga *saga, const App &app, int64_t updated,
  bool unchanged, bool authority, SagaFn complete);

} // namespace Zum

#endif /* zumd_app_effects_HH */
