//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_user_invite_HH
#define zumd_user_invite_HH

#include <zof/zumd_saga_user_invite.hh>

namespace Zum {

struct UserInviteSaga : public ZmHeap<UserInviteSaga>,
    public ZdbSaga<UserInviteSaga, DB> {
friend inline ZuStringT<"Zum.UserInviteSaga"> ZmHeapID(UserInviteSaga *);
friend Zfb::AsTable<"Zum.fbs.UserInvite"> ZfbFmt(UserInviteSaga *);

  using Base = ZdbSaga<UserInviteSaga, DB>;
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
  using Type = ZuStringT<"userInvite.v2">;
  static const ZdbSagaPhase	phases[];

  using ResultRef = ZmRef<AdminEditResult<User>>;

  User		before;
  User		values;
  Grant		grant;
  int64_t	updated = 0;
  IdemRequest	request;
  User		external;
  unsigned	error = 0;
  ResultRef	response;
  bool unchanged() const;
  ZumAPI void validate(Zdb_::SagaCompleteFn);
  ZumAPI User result() const;
  template <bool Fwd, bool Release> void invalidate(Zdb_::SagaCompleteFn complete);
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void insertUser(CompleteFn complete);
  template <bool Fwd> void insertGrant(CompleteFn complete);
  template <bool Fwd> void invalidateUser(CompleteFn complete);
  template <bool Fwd> void releaseInvalidation(CompleteFn complete);
  template <bool Fwd> void releaseUser(CompleteFn complete);
  template <bool Fwd> void updateGrant(CompleteFn complete);
  void finish(CompleteFn complete);

  UserInviteSaga() = default;
  UserInviteSaga(
    User before_, User values_, Grant grant_, int64_t updated_, IdemRequest request_,
    User external_);
  UserInviteSaga(UserInviteArgs args);
  void setError(unsigned value) { error = value; if (response) response->error = value; }
  static const Zdb_::SagaDef &def();
  ~UserInviteSaga() override;
};

} // namespace Zum

#endif /* zumd_user_invite_HH */
