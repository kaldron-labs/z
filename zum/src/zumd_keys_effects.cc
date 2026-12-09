//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_key_add.hh"
#include "saga/zumd_key_retire.hh"
#include "saga/zumd_key_binding.hh"
#include "saga/zumd_secret_rekey.hh"
#include <zof/zumd_db.hh>
#include "zumd_evidence_tbl.hh"
#include "zumd_issuer_tbl.hh"
#include "zumd_provider_tbl.hh"
#include "zumd_ssf_rx_tbl.hh"
#include <zof/zumd_key_db.hh>
#include <zof/zumd_saga_admin_ops.hh>
#include <zof/ZtlsSec.hh>
#include "zumd_saga_request.hh"
#include "zumd_tables.hh"

namespace Zum {

void registerSignKey(DB *db)
{
  db->signKeys = db->initTable<SignKey>("zum.sign_key");
}

void registerIssuer(DB *db)
{
  db->issuers = db->initTable<Issuer>("zum.issuer");
}

bool KeyAddSaga::unchanged() const
{ return false; }

static bool publicKeyValid(const SignKey &key, ZuBSpan expected = {})
{
  Bytes point;
  return signKeyPublic(key, point) &&
    (!expected || Ztls::ctEqual(point, expected));
}

template <bool Fwd> void KeyAddSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void KeyAddSaga::insertSignKey(CompleteFn complete)
{
  if constexpr (Fwd)
    if (auto code = validate()) { setError(code); complete(false); return; }
  auto table = db()->signKeys;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      ZdbRowRef<SignKey> row = new ZdbRow<SignKey>{table, ZdbShard{0}};
      this->insert(table, ZuMv(row), ZuMv(complete),
	[this](ZdbRow<SignKey> *row, CompleteFn &&complete) mutable {
	  new (row->ptr()) SignKey{result()};
	  complete(row->commit());
	});
    } else {
      this->template findDel<0>(table, 0, ZuFwdTuple(values.id), ZuMv(complete),
	[](ZdbRow<SignKey> *row, CompleteFn &&complete) mutable {
	  complete(!row || row->commit());
	});
    }
  });
}

void KeyAddSaga::finish(CompleteFn complete)
{
  StringVec ids;
  ids.push(values.id);
  requestComplete(this, request, ZuMv(ids), updated, ZuMv(complete));
}

unsigned KeyAddSaga::validate() const
{
  if (!values.id || values.id != before.id || !values.issuer || values.algorithm != "ES256" ||
      !values.publicJwk || bool(values.providerRef) == bool(values.privateMaterial) ||
      values.notBefore <= 0 || (values.retireAfter && values.retireAfter <= values.notBefore) ||
      updated <= 0 || !publicKeyValid(values)) return 400;
  return before.version ? 409 : 0;
}

SignKey KeyAddSaga::result() const
{
  SignKey item = values;
  item.state = State::Active;
  item.version = 1;
  item.created = item.updated = updated;
  return item;
}

constexpr ZdbSagaPhase KeyAddSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.sign_key, Insert, ZdbSagaBoth(insertSignKey)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &KeyAddSaga::def() { return define<keyAdd>(); }

bool KeyRetireSaga::unchanged() const
{ return false; }

template <bool Fwd> void KeyRetireSaga::openRequest(CompleteFn complete)
{
  requestInsert<Fwd>(this, request, ZuMv(complete));
}

template <bool Fwd> void KeyRetireSaga::updateSignKey(CompleteFn complete)
{
  db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0, ZuSeq<1, 2>>(db()->signKeys, 0, ZuFwdTuple(before.id),
      ZuMv(complete), [this](ZdbRow<SignKey> *row, CompleteFn &&complete) mutable {
	if (!row) { setError(404); complete(!Fwd); return; }
	if constexpr (Fwd) {
	  if (auto code = recordError(row->data())) {
	    setError(code); complete(false); return;
	  }
	  row->data().retireAfter = retireAfter;
	  row->data().state = State::Suspended;
	  row->data().version = before.version + 1;
	  row->data().updated = updated;
	} else {
	  row->data().retireAfter = before.retireAfter;
	  row->data().state = before.state;
	  row->data().version = before.version;
	  row->data().updated = before.updated;
	}
	complete(row->commit());
      });
  });
}

void KeyRetireSaga::finish(CompleteFn complete)
{
  requestComplete(this, request, {}, updated, ZuMv(complete));
}

unsigned KeyRetireSaga::recordError(const SignKey &item) const
{
  if (retireAfter <= updated) return 400;
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.version == UINT64_MAX ||
    item.state == State::Revoked || item.state == State::Consumed ? 409 : 0;
}

constexpr ZdbSagaPhase KeyRetireSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.sign_key, Update, ZdbSagaBoth(updateSignKey)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &KeyRetireSaga::def() { return define<keyRetire>(); }

void KeyBindingSaga::finish(CompleteFn complete)
{
  auto table = db()->issuers;
  table->run(0, [this, table, complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(table, 0, ZuFwdTuple(issuer), ZuMv(complete),
      [this](ZdbRow<Issuer> *row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	auto &value = row->data();
	if (value.keyCheck != beforeCheck || value.pendingKeyCheck != beforePending) {
	  complete(false); return;
	}
	value.keyCheck = afterCheck;
	value.pendingKeyCheck = afterPending;
	complete(row->commit());
      });
  });
}

constexpr ZdbSagaPhase KeyBindingSaga::phases[] = {
  ZdbSagaPhase(zum.issuer, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &KeyBindingSaga::def() { return define<keyBinding>(); }

template <bool Fwd, auto Field, typename Table, typename Key>
void SecretRekeySaga::replace(Table *table, Key key, Zdb_::SagaCompleteFn complete)
{
  table->run(0, [this, table, key = ZuMv(key),
    complete = ZuMv(complete)]() mutable {
    this->template findUpd<0>(table, 0, ZuMv(key), ZuMv(complete),
      [this](auto row, CompleteFn &&complete) mutable {
	if (!row) { complete(false); return; }
	auto &value = row->data().*Field;
	if constexpr (Fwd) {
	  if constexpr (!ZuIsSame<Table, SignKeyTable>{}) {
	    if (row->data().owner) { complete(false); return; }
	  }
	  if (value != before) { complete(false); return; }
	}
	value = Fwd ? after : before;
	complete(row->commit());
      });
  });
}

template <bool Fwd> void SecretRekeySaga::updateProvider(CompleteFn complete)
{
  if (field > SSFField) { complete(false); return; }
  if (field != ProviderField) { skip(ZuMv(complete)); return; }
  replace<Fwd, &Provider::clientSecret>(db()->providers,
    ZuTuple{providerID}, ZuMv(complete));
}

template <bool Fwd> void SecretRekeySaga::updateEvidence(CompleteFn complete)
{
  if (field != EvidenceField) { skip(ZuMv(complete)); return; }
  replace<Fwd, &Evidence::protectedRefreshToken>(db()->evidence,
    ZuTuple{appID, userID, providerID}, ZuMv(complete));
}

template <bool Fwd> void SecretRekeySaga::updateSignKey(CompleteFn complete)
{
  if (field != SignKeyField) { skip(ZuMv(complete)); return; }
  replace<Fwd, &SignKey::privateMaterial>(db()->signKeys,
    ZuTuple{keyID}, ZuMv(complete));
}

void SecretRekeySaga::finish(CompleteFn complete)
{
  if (field != SSFField) { skip(ZuMv(complete)); return; }
  replace<true, &SSFRx::callbackAuth>(db()->ssfRx,
    ZuTuple{keyID}, ZuMv(complete));
}

constexpr ZdbSagaPhase SecretRekeySaga::phases[] = {
  ZdbSagaPhase(zum.provider, Update, ZdbSagaBoth(updateProvider)),
  ZdbSagaPhase(zum.evidence, Update, ZdbSagaBoth(updateEvidence)),
  ZdbSagaPhase(zum.sign_key, Update, ZdbSagaBoth(updateSignKey)),
  ZdbSagaPhase(zum.ssf_rx, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &SecretRekeySaga::def() { return define<secretRekey>(); }

} // namespace Zum
