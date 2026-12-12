//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <string.h>

#include <iostream>

#include <zof/ZuSort.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZdbPQ.hh>

using namespace ZuTestUtil;

struct Row {
  int64_t a;
  int64_t b;
  int64_t c;
  int64_t d;

  int64_t operator [](unsigned i) const {
    switch (i) {
      case 0: return a;
      case 1: return b;
      case 2: return c;
      default: return d;
    }
  }
};

ZuDerive(Rows, (ZtArray<Row, ZtArrayHeapID<"ZdbPQ.ContRows">>));

static ZdbPQ::XFields fields(unsigned n)
{
  ZdbPQ::XFields fields;
  fields.size(n);
  for (unsigned i = 0; i < n; i++) {
    ZdbPQ::IDString id;
    id << char('a' + i);
    fields.push(ZdbPQ::XField{{}, ZuMv(id), nullptr, 0});
  }
  return fields;
}

static ZdbPQ::XKey key(unsigned n, uint64_t mask)
{
  ZdbPQ::XKey key;
  key.fields.size(n);
  unsigned descending = 0;
  for (unsigned i = 0; i < n; i++) {
    bool descend = mask & (uint64_t(1) << i);
    descending += descend;
    key.fields.push(ZdbPQ::XKeyField{
      ZdbPQ::XFieldIx(i), uint8_t(descend)});
  }
  key.descending = descending;
  key.direction = !descending ? ZdbPQ::XKey::Ascending :
    descending == n ? ZdbPQ::XKey::Descending : ZdbPQ::XKey::Mixed;
  return key;
}

static int compare(
  const Row &l, const Row &r, const ZdbPQ::XKey &key, unsigned begin)
{
  unsigned n = key.fields.length();
  for (unsigned i = begin; i < n; i++) {
    int cmp = ZuCmp<int64_t>::cmp(l[i], r[i]);
    if (cmp) return key.fields[i].descend() ? -cmp : cmp;
  }
  return 0;
}

static bool selected(
  const Row &row, const ZdbPQ::XKey &key,
  unsigned begin, bool inclusive)
{
  Row cursor{1, 1, 1, 1};
  for (unsigned i = 0; i < begin; i++)
    if (row[i] != cursor[i]) return false;
  if (begin >= key.fields.length()) return true;
  int cmp = compare(row, cursor, key, begin);
  return cmp > 0 || (inclusive && !cmp);
}

static PGresult *exec(PGconn *conn, const char *sql)
{
  PGresult *res = PQexec(conn, sql);
  auto status = PQresultStatus(res);
  if (status != PGRES_COMMAND_OK && status != PGRES_TUPLES_OK) {
    std::cerr << PQerrorMessage(conn);
    PQclear(res);
    return nullptr;
  }
  return res;
}

static PGresult *exec(PGconn *conn, const ZdbPQ::SQLString &sql)
{
  return exec(conn, sql.data());
}

static Rows fixture()
{
  Rows rows;
  rows.size(81);
  for (int64_t a = 0; a < 3; a++)
    for (int64_t b = 0; b < 3; b++)
      for (int64_t c = 0; c < 3; c++)
	for (int64_t d = 0; d < 3; d++)
	  rows.push(Row{a, b, c, d});
  return rows;
}

static bool check(
  PGconn *conn, const Rows &rows, unsigned n,
  uint64_t mask, unsigned begin, bool inclusive)
{
  auto fields_ = fields(n);
  auto key_ = key(n, mask);
  ZdbPQ::SQLString sql;
  sql << "SELECT ";
  for (unsigned i = 0; i < n; i++) {
    if (i) sql << ',';
    sql << '"' << fields_[i].id_ << '"';
  }
  sql << " FROM zdbpq_cont WHERE ";
  for (unsigned i = 0; i < begin; i++) {
    if (i) sql << " AND ";
    sql << '"' << fields_[i].id_ << "\"=1::int8";
  }
  if (begin < n) {
    if (begin) sql << " AND ";
    ZdbPQ::continuation(sql, fields_, key_, begin, inclusive,
      [](ZdbPQ::SQLString &sql, unsigned) { sql << "1::int8"; });
  }
  if (begin < n) {
    sql << " ORDER BY ";
    for (unsigned i = begin; i < n; i++) {
      if (i > begin) sql << ',';
      sql << '"' << fields_[i].id_ << '"';
      if (key_.fields[i].descend()) sql << " DESC";
    }
  }
  PGresult *res = exec(conn, sql);
  if (!res) return false;

  Rows expected;
  expected.size(rows.length());
  rows.all([&expected, &key_, begin, inclusive](const Row &row) {
    if (selected(row, key_, begin, inclusive)) expected.push(row);
  });
  ZuSort(expected.data(), expected.length(),
    [&key_, begin](const Row &l, const Row &r) {
      return compare(l, r, key_, begin);
    });

  bool matched = unsigned(PQntuples(res)) == expected.length() &&
    unsigned(PQnfields(res)) == n;
  for (unsigned i = 0; matched && i < expected.length(); i++)
    for (unsigned j = 0; j < n; j++)
      if (strtoll(PQgetvalue(res, i, j), nullptr, 10) != expected[i][j]) {
	matched = false;
	break;
      }
  PQclear(res);
  return matched;
}

static void continuations(const char *connect)
{
  ZuTestScopeRT(continuations);
  PGconn *conn = PQconnectdb(connect);
  ZuCheckRT(PQstatus(conn) == CONNECTION_OK, log_("connect"));
  if (PQstatus(conn) != CONNECTION_OK) {
    PQfinish(conn);
    return;
  }
  PGresult *res = exec(conn,
    "CREATE TEMP TABLE zdbpq_cont AS SELECT "
    "a::int8, b::int8, c::int8, d::int8 "
    "FROM generate_series(0, 2) a, generate_series(0, 2) b, "
    "generate_series(0, 2) c, generate_series(0, 2) d");
  ZuCheckRT(res, log_("fixture"));
  if (!res) {
    PQfinish(conn);
    return;
  }
  PQclear(res);
  auto rows = fixture();
  bool matched = true;
  unsigned queries = 0;
  for (unsigned n = 1; n <= 4; n++)
    for (uint64_t mask = 0; mask < (uint64_t(1) << n); mask++)
      for (unsigned begin = 0; begin <= n; begin++)
	for (bool inclusive : {false, true}) {
	  matched &= check(conn, rows, n, mask, begin, inclusive);
	  ++queries;
	}
  ZuCheckRT(matched, log_("PostgreSQL results match lexicographic oracle"));
  ZuCheckRT(queries == 256, log_("all direction/group/inclusive combinations"));
  PQfinish(conn);
}

#if ZdbPQ_USE_PGXS
static constexpr char LowerUInt[] = "'9223372036854775807'::uint8";
static constexpr char CursorVec[] = "ARRAY['-4'::int1,'8'::int1]";
#else
static constexpr char LowerUInt[] = "decode('7fffffffffffffff','hex')";
static constexpr char CursorVec[] = "ARRAY[decode('7c','hex'),decode('88','hex')]";
#endif

static bool affectedFixture(PGconn *conn)
{
  ZdbPQ::SQLString sql;
  sql << "CREATE TEMP TABLE zdbpq_typed AS WITH corpus (id, a, b) AS (VALUES ";
#if ZdbPQ_USE_PGXS
  const char *b = "'18446744073709551615'::uint8";
  const char *high = "ARRAY['7'::int1]", *mid = "ARRAY['-4'::int1]";
  const char *low = "ARRAY['-9'::int1,'9'::int1]";
  const char *empty = "ARRAY[]::int1[]", *zero = "ARRAY['0'::int1]";
  const char *shard = "(n%4)::text::uint1", *un = "(n*8+id)::text::uint8";
  const char *sn = "(n*8+id)::text::uint16";
#else
  const char *b = "decode('ffffffffffffffff','hex')";
  const char *high = "ARRAY[decode('87','hex')]", *mid = "ARRAY[decode('7c','hex')]";
  const char *low = "ARRAY[decode('77','hex'),decode('89','hex')]";
  const char *empty = "ARRAY[]::bytea[]", *zero = "ARRAY[decode('80','hex')]";
  const char *shard = "decode(lpad(to_hex(n%4),2,'0'),'hex')";
  const char *un = "decode(lpad(to_hex(n*8+id),16,'0'),'hex')";
  const char *sn = "decode(lpad(to_hex(n*8+id),32,'0'),'hex')";
#endif
  const char *a = LowerUInt;
  sql << "(1," << a << ',' << high << "),(2," << a << ',' << mid << "),(3," << a << ','
    << CursorVec << "),(4," << a << ',' << low << "),(5," << a << ',' << mid << "),(6," << a
    << ',' << empty << "),(7," << b << ',' << high << "),(8," << b << ',' << zero
    << ")) SELECT n,a,b,(n*8+id)::bigint AS c," << shard << " AS shard," << un
    << " AS un," << sn << " AS sn FROM corpus CROSS JOIN generate_series(0,4095) n;"
    << "ALTER TABLE zdbpq_typed ADD CONSTRAINT zdbpq_typed_pk PRIMARY KEY (shard,un);"
    << "CREATE INDEX zdbpq_typed_key ON zdbpq_typed (a,b DESC,c); ANALYZE zdbpq_typed";
  auto result = exec(conn, sql);
  if (!result) return false;
  PQclear(result);
  return true;
}

template <typename Param>
static void affectedWhere(
  ZdbPQ::SQLString &sql, unsigned prefix, bool inclusive, Param &&param)
{
  auto fields_ = fields(3);
  auto key_ = key(3, 2);
  if (prefix) {
    sql << "a=";
    param(sql, 0);
    sql << " AND ";
  }
  ZdbPQ::continuation(sql, fields_, key_, prefix, inclusive, param);
}

static bool affectedCheck(PGconn *conn)
{
  constexpr unsigned expected[] = {1, 3, 2, 5, 4, 6, 7, 8};
  for (unsigned prefix : {0U, 1U}) {
    for (unsigned i = 0; i < 8; ++i) {
      for (bool inclusive : {false, true}) {
	ZdbPQ::SQLString sql;
	sql << "SELECT c FROM zdbpq_typed WHERE n=0 AND ";
	affectedWhere(sql, prefix, inclusive, [cursor = expected[i]](auto &sql, unsigned i) {
	  sql << "(SELECT " << char('a' + i)
	    << " FROM zdbpq_typed WHERE c=" << ZuBoxed(cursor) << ')';
	});
	sql << " ORDER BY a,b DESC,c";
	auto result = exec(conn, sql);
	if (!result) return false;
	unsigned first = i + !inclusive, end = prefix && i < 6 ? 6 : 8;
	bool ok = unsigned(PQntuples(result)) == end - first;
	for (unsigned j = first; ok && j < end; ++j)
	  ok = strtoul(PQgetvalue(result, j - first, 0), nullptr, 10) == expected[j];
	PQclear(result);
	if (!ok) return false;
      }
    }
  }
  return true;
}

static bool explain(PGconn *conn, const ZdbPQ::SQLString &sql, const char *index)
{
  auto result = exec(conn, sql);
  if (!result) return false;
  bool indexed = false;
  for (int i = 0, n = PQntuples(result); i < n; ++i) {
    auto line = PQgetvalue(result, i, 0);
    log_(line);
    indexed |= strstr(line, index) != nullptr;
  }
  PQclear(result);
  return indexed;
}

static void affected(const char *connect)
{
  ZuTestScopeRT(affected);
  auto conn = PQconnectdb(connect);
  ZuGuard disconnect{[conn] { PQfinish(conn); }};
  bool connected = conn && PQstatus(conn) == CONNECTION_OK;
  ZuCheckRT(connected, log_("connect"));
  if (!connected) return;
  bool created = affectedFixture(conn);
  ZuCheckRT(created, log_("mixed unsigned and vector key fixture"));
  if (!created) return;
  ZuCheckRT(affectedCheck(conn),
    log_("mixed-direction vector continuations match independent row IDs"));

  auto sizes = exec(conn, "SELECT pg_relation_size('zdbpq_typed'), "
    "pg_relation_size('zdbpq_typed_key'), pg_relation_size('zdbpq_typed_pk')");
  ZuCheckRT(sizes, log_("fixture size measurements"));
  if (sizes) {
    log_("heap bytes ", PQgetvalue(sizes, 0, 0), ", continuation index bytes ",
      PQgetvalue(sizes, 0, 1), ", primary key bytes ", PQgetvalue(sizes, 0, 2));
    PQclear(sizes);
  }
  ZdbPQ::SQLString query;
  query << "PREPARE zdbpq_cursor AS SELECT c FROM zdbpq_typed WHERE ";
  affectedWhere(query, 1, false, [](auto &sql, unsigned i) { sql << '$' << ZuBoxed(i + 1); });
  query << " ORDER BY b DESC,c LIMIT 15";
  auto prepared = exec(conn, query);
  ZuCheckRT(prepared, log_("prepare continuation query"));
  if (!prepared) return;
  PQclear(prepared);
  query.null();
  query << "EXPLAIN (ANALYZE, BUFFERS) EXECUTE zdbpq_cursor("
    << LowerUInt << ',' << CursorVec << ",3)";
  ZuCheckRT(explain(conn, query, "zdbpq_typed_key"), log_("continuation uses B-tree"));
  query.null();
  query << "EXPLAIN (ANALYZE, BUFFERS) SELECT un,sn FROM zdbpq_typed WHERE shard="
#if ZdbPQ_USE_PGXS
    "'1'::uint1"
#else
    "decode('01','hex')"
#endif
    " ORDER BY un DESC LIMIT 1";
  ZuCheckRT(explain(conn, query, "Index Scan Backward using zdbpq_typed_pk"),
    log_("last UN uses backward primary-key B-tree scan"));
}

int main()
{
  const char *connect = ::getenv("ZDB_CONNECT");
  if (!connect || !*connect) {
    std::cout << "1..0 # SKIP ZDB_CONNECT is required\n";
    return 0;
  }
  ZuTestMain();
  ZuTestCall(continuations, connect);
  ZuTestCall(affected, connect);
  return 0;
}
