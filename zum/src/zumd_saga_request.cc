//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zumd_saga_request.hh"
#include "zumd_tables.hh"
#include "zumd_idem_request_tbl.hh"
#include <zof/zumd_db.hh>

namespace Zum {

void registerIdemRequest(DB *db) { db->requests = db->initTable<IdemRequest>("zum.request"); }

template <bool Fwd>
void requestInsert(
  ZdbAnySaga *saga,
  const IdemRequest &request, Zdb_::SagaCompleteFn complete)
{
  if (!request.idempotence) {
    saga->skip(ZuMv(complete));
    return;
  }
  auto table = static_cast<DB *>(saga->db())->requests;
  table->run(0, [saga, &request, table, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      ZdbRowRef<IdemRequest> row =
	new ZdbRow<IdemRequest>{table, ZdbShard{0}};
      saga->insert(table, ZuMv(row), ZuMv(complete),
	[saga, &request](ZdbRow<IdemRequest> *row, Zdb_::SagaCompleteFn &&complete) mutable {
	  new (row->ptr()) IdemRequest{request};
	  row->data().owner = saga->id();
	  row->data().sagaID = saga->id();
	  complete(row->commit());
	});
    } else {
      saga->findDel<0>(table, 0,
	ZuFwdTuple(request.actorKind, request.actorID, request.operation,
	  request.idempotence), ZuMv(complete),
	[](ZdbRow<IdemRequest> *row, Zdb_::SagaCompleteFn &&complete) mutable {
	  complete(!row || row->commit());
	});
    }
  });
}

template void requestInsert<true>(
  ZdbAnySaga *, const IdemRequest &, Zdb_::SagaCompleteFn);
template void requestInsert<false>(
  ZdbAnySaga *, const IdemRequest &, Zdb_::SagaCompleteFn);

void requestComplete(
  ZdbAnySaga *saga, const IdemRequest &request,
  StringVec ids, int64_t updated, Zdb_::SagaCompleteFn complete)
{
  if (!request.idempotence) {
    saga->skip(ZuMv(complete));
    return;
  }
  auto table = static_cast<DB *>(saga->db())->requests;
  table->run(0, [saga, &request, table, ids = ZuMv(ids), updated,
      complete = ZuMv(complete)]() mutable {
    saga->findUpd<0>(table, 0,
      ZuFwdTuple(request.actorKind, request.actorID, request.operation,
	request.idempotence), ZuMv(complete),
      [saga, &request, ids = ZuMv(ids), updated](ZdbRow<IdemRequest> *row,
	  Zdb_::SagaCompleteFn &&complete) mutable {
	if (!row || row->data().owner != saga->id()) {
	  complete(false);
	  return;
	}
	auto &current = row->data();
	current.status = RequestStatus::Complete;
	current.resultIDs = ZuMv(ids);
	current.version = request.version + 1;
	current.updated = updated;
	current.owner = 0;
	complete(row->commit());
      });
  });
}

} // namespace Zum
