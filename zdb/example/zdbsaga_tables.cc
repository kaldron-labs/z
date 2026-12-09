//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zdbsaga_db.hh"
#include "zdbsaga_transfer_impl.hh"
#include <zof/ZmBlock.hh>

namespace zdbsaga {

struct Account {
friend ZuStringT<"Zdb.Example.Account"> ZdbHeapID(Account *);
friend ZuUnsigned<128> ZdbBufSize(Account *);
friend ZuStringT<"Zdb.Example.Account.Buf"> ZdbBufHeapID(Account *);
friend Zfb::AsTable<"zdbsaga.fbs.Account"> ZfbFmt(Account *);

  uint64_t	id = 0;
  int64_t	balance = 0;
};

ZfStruct(, (Account, FB),
  (id,		(Ctor<0>, Keys<0>),	UInt64),
  (balance,	(Ctor<1>, Mutable),	Int64));

ZfStructImpl(Account);
ZfStructImpl(Account, FB);

ZtEnumNS(, TransferStatus, int8_t, Pending, Complete);
namespace TransferStatus {
  Zfb::AsEnum<"zdbsaga.fbs.TransferStatus"> ZfbFmt(Map *);
}
ZtEnumImplNS(TransferStatus);

struct Transfer {
friend ZuStringT<"Zdb.Example.Transfer"> ZdbHeapID(Transfer *);
friend ZuUnsigned<192> ZdbBufSize(Transfer *);
friend ZuStringT<"Zdb.Example.Transfer.Buf"> ZdbBufHeapID(Transfer *);
friend Zfb::AsTable<"zdbsaga.fbs.Transfer"> ZfbFmt(Transfer *);

  uint64_t	id = 0;
  uint64_t	fromID = 0;
  uint64_t	toID = 0;
  int64_t	amount = 0;
  int8_t	status = TransferStatus::Pending;
};

ZfStruct(, (Transfer, FB),
  (id,		(Ctor<0>, Keys<0>),				UInt64),
  (fromID,	(Ctor<1>),					UInt64),
  (toID,	(Ctor<2>),					UInt64),
  (amount,	(Ctor<3>),					Int64),
  (status,	(Ctor<4>, Enum<TransferStatus::Map>, Mutable),	Int8));

ZfStructImpl(Transfer);
ZfStructImpl(Transfer, FB);

ZdbTableDerive(AccountTable, Account);
ZdbTableDerive(TransferTable, Transfer);

ZdbShard transferShard(uint64_t id) { return (id - 1) & 1; }
static ZdbShard accountShard(uint64_t id) { return (id - 1) & 1; }

void registerTables(DB *db)
{
  db->transfers = db->initTable<Transfer>("transfer");
  db->accounts = db->initTable<Account>("account");
}

template <bool Fwd> void BalanceTransfer::openTransfer(CompleteFn complete) {
  auto table = db()->transfers;
  auto shard = transferShard(transferID);
  table->run(shard, [this, table, shard, complete = ZuMv(complete)]() mutable {
    if constexpr (Fwd) {
      ZdbRowRef<Transfer> row = new ZdbRow<Transfer>{table, shard};
      insert(table, ZuMv(row), ZuMv(complete),
	[this](ZdbRow<Transfer> *row, CompleteFn &&complete) {
	  new (row->ptr()) Transfer{
	    transferID, fromID, toID, amount, TransferStatus::Pending};
	  complete(bool(row->commit()));
	});
    } else {
      findDel<0>(table, shard, ZuFwdTuple(transferID), ZuMv(complete),
	[](ZdbRow<Transfer> *row, CompleteFn &&complete) {
	  complete(bool(row->commit()));
	});
    }
  });
}

template <bool Fwd> void BalanceTransfer::debit(CompleteFn complete) {
  db()->accounts->run(accountShard(fromID),
    [this, complete = ZuMv(complete)]() mutable {
      auto shard = accountShard(fromID);
      this->template findUpd<0>(db()->accounts, shard, ZuFwdTuple(fromID),
	ZuMv(complete), [this](ZdbRow<Account> *row, CompleteFn &&complete) mutable {
	  if constexpr (Fwd)
	    row->data().balance -= amount;
	  else
	    row->data().balance += amount;
	  complete(bool(row->commit()));
	});
    });
}

template <bool Fwd> void BalanceTransfer::credit(CompleteFn complete) {
  db()->accounts->run(accountShard(toID),
    [this, complete = ZuMv(complete)]() mutable {
      auto shard = accountShard(toID);
      this->template findUpd<0>(db()->accounts, shard, ZuFwdTuple(toID),
	ZuMv(complete), [this](ZdbRow<Account> *row, CompleteFn &&complete) mutable {
	  if constexpr (Fwd)
	    row->data().balance += amount;
	  else
	    row->data().balance -= amount;
	  complete(bool(row->commit()));
	});
    });
}

void BalanceTransfer::finish(CompleteFn complete) {
  db()->transfers->run(transferShard(transferID),
    [this, complete = ZuMv(complete)]() mutable {
      auto shard = transferShard(transferID);
      this->template findUpd<0>(
	db()->transfers, shard, ZuFwdTuple(transferID),
	ZuMv(complete), [](ZdbRow<Transfer> *row, CompleteFn &&complete) mutable {
	  row->data().status = TransferStatus::Complete;
	  complete(bool(row->commit()));
	});
    });
}

constexpr ZdbSagaPhase BalanceTransfer::phases[] = {
  ZdbSagaPhase(transfer, Insert, ZdbSagaBoth(openTransfer)),
  ZdbSagaPhase(account, Update, ZdbSagaBoth(debit)),
  ZdbSagaPhase(account, Update, ZdbSagaBoth(credit)),
  ZdbSagaPhase(transfer, Update, ZdbSagaFn(finish))
};

const Zdb_::SagaDef &BalanceTransfer::def() { return define<decode>(); }

bool accountInsert(
    AccountTable *table, ZdbShard shard, uint64_t id, int64_t balance)
{
  return ZmBlock<bool>{}([
      table, shard, id, balance](auto wake) mutable {
    table->run(shard, [
	table, shard, id, balance, wake = ZuMv(wake)]() mutable {
      ZdbRowRef<Account> row = new ZdbRow<Account>{table, shard};
      table->insert(row, [
	id, balance, wake = ZuMv(wake)](ZdbRow<Account> *row) mutable {
	if (!row) { wake(false); return; }
	new (row->ptr()) Account{id, balance};
	wake(bool(row->commit()));
      });
    });
  });
}

bool accountBalance(
    AccountTable *table, ZdbShard shard, uint64_t id, int64_t &balance)
{
  auto result = ZmBlock<bool, int64_t>{}([table, shard, id](auto wake) {
    table->run(shard, [table, shard, id, wake = ZuMv(wake)]() mutable {
      table->find<0>(shard, ZuFwdTuple(id),
	[wake = ZuMv(wake)](ZdbRowRef<Account> row) mutable {
	  wake(bool(row), row ? row->data().balance : 0);
	});
    });
  });
  if (!result.p<0>()) return false;
  balance = result.p<1>();
  return true;
}

bool transferComplete(
    TransferTable *table, ZdbShard shard, uint64_t id)
{
  return ZmBlock<bool>{}([table, shard, id](auto wake) mutable {
    table->run(shard, [
	table, shard, id, wake = ZuMv(wake)]() mutable {
      table->find<0>(shard, ZuFwdTuple(id), [
	  wake = ZuMv(wake)](ZdbRowRef<Transfer> row) mutable {
	wake(row && row->data().status == TransferStatus::Complete);
      });
    });
  });
}

} // namespace zdbsaga
