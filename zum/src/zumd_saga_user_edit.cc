//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/zumd_saga_user_edit.hh>
#include <zof/zumd_identity_db.hh>
#include <zof/zumd_app_db.hh>
#include <zof/zumd_provider_db.hh>
#include <zof/zumd_key_db.hh>
#include <zof/zumd_request_db.hh>
#include <zof/zumd_saga_admin_ops.hh>

namespace Zum {

struct UserEditSaga : public ZmHeap<UserEditSaga>,
    public ZdbSaga<UserEditSaga, DB> {
friend inline ZuStringT<"Zum.UserEditSaga"> ZmHeapID(UserEditSaga *);
friend Zfb::AsTable<"Zum.fbs.UserEdit"> ZfbFmt(UserEditSaga *);

  using Base = ZdbSaga<UserEditSaga, DB>;
  using Base::db;
  using Base::id;
  using Base::iteration;
  using Base::skip;
  using Base::insert;
  using Base::update;
  using Base::findUpd;
  using Base::findDel;
  using Base::result_;
  using Base::shard;
  using Type = ZuStringT<"userEdit.v1">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<User>>;

  User		before;
  String	ifMatch;
  String	profile;
  int64_t	updated = 0;
  IdemRequest	request;
  bool		stateOnly = false;
  State::T	state = State::Pending;
  String	email;
  uint8_t	fields = 0;
  unsigned	error = 0;
  ResultRef	response;

  bool unchanged() const { return stateOnly && state == before.state; }
  ZumAPI unsigned userError(const User &) const;

  template <bool Fwd> void openRequest(CompleteFn complete) {
    requestInsert<Fwd>(this, db()->requests, request, ZuMv(complete));
  }
  template <bool Fwd> void updateUser(CompleteFn complete) {
    if constexpr (!Fwd)
      if (unchanged()) { this->skip(ZuMv(complete)); return; }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      db()->users->template find<0>(0, ZuFwdTuple(before.id),
	[this, complete = ZuMv(complete)](ZdbRowRef<User> row) mutable {
	  if (!row) { setError(404); complete(!Fwd); return; }
	  if (unchanged()) {
	    setError(userError(row->data()));
	    if (error) complete(false);
	    else this->skip(ZuMv(complete));
	    return;
	  }
	  this->update(db()->users, ZuMv(row), ZuMv(complete),
	    [this](ZdbRow<User> *row, CompleteFn &&complete) mutable {
	      if constexpr (Fwd) {
		if (auto code = userError(row->data())) {
		  setError(code); complete(false); return;
		}
		if (stateOnly) row->data().state = state;
		else {
		  if (fields & 1U) row->data().profile = profile;
		  if (fields & 2U) row->data().email = email;
		}
		row->data().version = before.version + 1;
		row->data().authVersion = before.authVersion + stateOnly;
		row->data().updated = updated;
		row->data().owner = this->id();
	      } else row->data() = before;
	      complete(row->commit());
	    });
	});
    });
  }
  template <bool Fwd> void releaseUser(CompleteFn complete) {
    if (unchanged()) { this->skip(ZuMv(complete)); return; }
    db()->shardRun(0, [this, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->users, 0, ZuFwdTuple(before.id),
	ZuMv(complete), [this](ZdbRow<User> *row, CompleteFn &&complete) mutable {
	  if (!row) { complete(!Fwd); return; }
	  row->data().owner = Fwd ? uint128_t{0} : this->id();
	  complete(row->commit());
	});
    });
  }
  void finish(CompleteFn complete) {
    requestComplete(this, db()->requests, request, {}, updated, ZuMv(complete));
  }

  UserEditSaga() = default;
  UserEditSaga(
    User before_, String ifMatch_, String profile_, int64_t updated_, IdemRequest request_,
    bool stateOnly_, State::T state_, String email_, uint8_t fields_)
  :
    before{ZuMv(before_)},
    ifMatch{ZuMv(ifMatch_)},
    profile{ZuMv(profile_)},
    updated{ZuMv(updated_)},
    request{ZuMv(request_)},
    stateOnly{ZuMv(stateOnly_)},
    state{ZuMv(state_)},
    email{ZuMv(email_)},
    fields{ZuMv(fields_)} { }
  UserEditSaga(UserEditArgs args) :
    UserEditSaga{
      ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.profile), ZuMv(args.updated),
      ZuMv(args.request), ZuMv(args.stateOnly), ZuMv(args.state), ZuMv(args.email),
      ZuMv(args.fields)}
  {
    response = ZuMv(args.result);
  }
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  ~UserEditSaga() override;
};

constexpr ZdbSagaPhase UserEditSaga::phases[] = {
  ZdbSagaPhase(zum.request, Insert, ZdbSagaBoth(openRequest)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(updateUser)),
  ZdbSagaPhase(zum.user, Update, ZdbSagaBoth(releaseUser)),
  ZdbSagaPhase(zum.request, Update, ZdbSagaFn(finish))
};

ZfStruct(, (UserEditSaga, FB),
  (before,	(Ctor<0>),			UDT),
  (ifMatch,	(Ctor<1>),			String),
  (profile,	(Ctor<2>),			String),
  (updated,	(Ctor<3>),			Int64),
  (request,	(Ctor<4>),			UDT),
  (stateOnly,	(Ctor<5>),			Bool),
  (state,	(Ctor<6>, Enum<State::Map>),	Int8),
  (email,	(Ctor<7>),			String),
  (fields,	(Ctor<8>),			UInt8));

unsigned UserEditSaga::userError(const User &item) const
{
  if (stateOnly ? state < 0 || state >= State::N : !fields || (fields & ~3U))
    return 400;
  String etag{"\"v"};
  etag << item.version << '"';
  if (ifMatch != etag || item.version != before.version) return 412;
  return !before.version || before.owner || item.owner ||
    item.authVersion != before.authVersion ||
    (stateOnly && (item.source != UserSource::Local ||
      item.state == State::Revoked ||
      (state == State::Active && (item.state == State::Pending || !item.handle)))) ||
    (!unchanged() && (before.version == UINT64_MAX ||
      (stateOnly && before.authVersion == UINT64_MAX))) ? 409 : 0;
}

UserEditSaga::~UserEditSaga() = default;

SagaRef userEdit(ZuBSpan data) {
  return UserEditSaga::load(data);
}

Zdb_::SagaDef userEditDef() {
  return UserEditSaga::def();
}
SagaRef userEdit(UserEditArgs args) {
  return new UserEditSaga{ZuMv(args)};
}

} // namespace Zum
