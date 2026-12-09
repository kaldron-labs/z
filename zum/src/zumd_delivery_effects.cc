//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_ssf_delivery_add.hh"
#include <zof/zumd_db.hh>
#include "zumd_ssf_delivery_tbl.hh"
#include "zumd_ssf_rx_tbl.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerSSFRx(DB *db)
{
  db->ssfRx = db->initTable<SSFRx>("zum.ssf_rx");
}

void registerSSFDelivery(DB *db)
{
  db->ssfDeliveries = db->initTable<SSFDelivery>("zum.ssf_delivery");
}

template <bool Fwd> void SSFDeliveryAddSaga::insertSsfDelivery(CompleteFn complete)
{
  auto table = db()->ssfDeliveries;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      ZdbRowRef<SSFDelivery> row =
	new ZdbRow<SSFDelivery>{table, ZdbShard{0}};
      insert(table, ZuMv(row), ZuMv(complete),
	[this](ZdbRow<SSFDelivery> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(false); return; }
	  new (row->ptr()) SSFDelivery{delivery};
	  row->data().owner = id();
	  complete(row->commit());
	});
    } else {
      this->template findDel<0>(table, 0,
	ZuFwdTuple(delivery.eventID, delivery.receiverID),
	ZuMv(complete), [this](ZdbRow<SSFDelivery> *row,
	    CompleteFn &&complete) mutable {
	  if (!row || row->data().owner != id()) {
	    complete(true);
	    return;
	  }
	  complete(row->commit());
	});
    }
  });
}

void SSFDeliveryAddSaga::finish(CompleteFn complete)
{
  auto table = db()->ssfDeliveries;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(table, 0,
      ZuFwdTuple(delivery.eventID, delivery.receiverID), ZuMv(complete),
      [this](ZdbRow<SSFDelivery> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	auto &item = row->data();
	if (item.owner != id()) { complete(false); return; }
	item.owner = 0;
	complete(row->commit());
      });
  });
}

constexpr ZdbSagaPhase SSFDeliveryAddSaga::phases[] = {
  ZdbSagaPhase(zum.ssf_delivery, Insert, ZdbSagaBoth(insertSsfDelivery)),
  ZdbSagaPhase(zum.ssf_delivery, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &SSFDeliveryAddSaga::def() { return define<ssfDeliveryAdd>(); }

} // namespace Zum
