//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <algorithm>
#include <bit>
#include <iostream>
#include <limits>
#include <string_view>
#include <tuple>
#include <vector>

#include <arrow/api.h>
#include <arrow/io/api.h>
#include <parquet/arrow/reader.h>
#include <parquet/arrow/writer.h>
#include <parquet/file_reader.h>

static constexpr int64_t Epoch = 1577836800000000000LL;
static constexpr const char *Prices[] = {"open", "high", "low", "close", "volume"};

struct Row {
  const char	*symbol;
  const char	*currency;
  int64_t	offset;
  int64_t	count;
  double	price;
  bool		nullPrice = false;
  bool		nullTime = false;
  bool		nullCount = false;
};

static auto table(const char *path)
{
  PARQUET_ASSIGN_OR_THROW(auto input, arrow::io::ReadableFile::Open(path));
  PARQUET_ASSIGN_OR_THROW(auto reader, parquet::arrow::OpenFile(input,
    arrow::default_memory_pool()));
  std::shared_ptr<arrow::Table> data;
  PARQUET_THROW_NOT_OK(reader->ReadTable(&data));
  return std::pair{data, reader->parquet_reader()->metadata()};
}

static void write(const char *kind, const char *path)
{
  using Limit = std::numeric_limits<int64_t>;
  const Row base[] = {
    {"AAPL", "USD", 0, Limit::min(), 7.25},
    {"MSFT", "USD", 0, 4, 0., true},
    {"MSFT", "USD", 1, 2, std::numeric_limits<double>::quiet_NaN()},
    {"AAPL", "USD", 2, Limit::max(), -0.},
  };
  const Row late[] = {
    {"MSFT", "USD", 2, 5, 12.},
    {"AAPL", "USD", 1, 3, 3.},
    {"AAPL", "USD", 1, 8, 8.},
    {"AAPL", "USD", 1, 8, 8.},
    {"AAPL", "USD", 3, 0, 9., false, false, true},
  };
  const Row bad[] = {
    {"AAPL", "USD", 4, 11, 0., false, true},
    {"MSFT", "USD", 4, 12, 3.},
  };
  const Row conflict[] = {
    {"AAPL", "CAD", 4, 11, 0.},
    {"MSFT", "USD", 4, 12, 3.},
  };
  std::string_view name{kind};
  auto rows = base;
  auto length = std::size(base);
  if (name == "late") {
    rows = late;
    length = std::size(late);
  } else if (name == "bad") {
    rows = bad;
    length = std::size(bad);
  } else if (name == "conflict") {
    rows = conflict;
    length = std::size(conflict);
  } else if (name != "base") {
    throw parquet::ParquetException("unknown fixture kind");
  }

  arrow::StringBuilder symbol, currency;
  arrow::Int64Builder timestamp, tradeCount;
  arrow::DoubleBuilder price;
  for (unsigned i = 0; i < length; ++i) {
    const auto &row = rows[i];
    PARQUET_THROW_NOT_OK(symbol.Append(row.symbol));
    PARQUET_THROW_NOT_OK(currency.Append(row.currency));
    PARQUET_THROW_NOT_OK(
      row.nullTime ? timestamp.AppendNull() : timestamp.Append(Epoch + row.offset));
    PARQUET_THROW_NOT_OK(row.nullCount ? tradeCount.AppendNull() : tradeCount.Append(row.count));
    PARQUET_THROW_NOT_OK(row.nullPrice ? price.AppendNull() : price.Append(row.price));
  }
  PARQUET_ASSIGN_OR_THROW(auto s, symbol.Finish());
  PARQUET_ASSIGN_OR_THROW(auto c, currency.Finish());
  PARQUET_ASSIGN_OR_THROW(auto t, timestamp.Finish());
  PARQUET_ASSIGN_OR_THROW(auto n, tradeCount.Finish());
  PARQUET_ASSIGN_OR_THROW(auto p, price.Finish());
  auto output = name == "late" ?
    arrow::Table::Make(arrow::schema({
      arrow::field("price", arrow::float64()), arrow::field("timestamp", arrow::int64()),
      arrow::field("symbol", arrow::utf8()), arrow::field("trade_count", arrow::int64()),
      arrow::field("currency", arrow::utf8())
    }), {p, t, s, n, c}) :
    arrow::Table::Make(arrow::schema({
      arrow::field("symbol", arrow::utf8()), arrow::field("currency", arrow::utf8()),
      arrow::field("timestamp", arrow::int64()), arrow::field("trade_count", arrow::int64()),
      arrow::field("price", arrow::float64())
    }), {s, c, t, n, p});
  PARQUET_ASSIGN_OR_THROW(auto sink, arrow::io::FileOutputStream::Open(path));
  auto props = parquet::WriterProperties::Builder()
    .compression(parquet::Compression::ZSTD)
    ->data_page_version(parquet::ParquetDataPageVersion::V1)
    ->disable_dictionary()->enable_dictionary("symbol")->build();
  PARQUET_THROW_NOT_OK(parquet::arrow::WriteTable(*output, arrow::default_memory_pool(),
    sink, 2, props));
  PARQUET_THROW_NOT_OK(sink->Close());
}

static auto column(const arrow::Table &data, const char *name, arrow::Type::type type)
{
  auto result = data.GetColumnByName(name);
  if (!result || result->type()->id() != type)
    throw parquet::ParquetException(std::string{"missing or mistyped column "} + name);
  return result;
}

template <typename T>
static auto scalar(const arrow::ChunkedArray &array, int64_t i)
{
  PARQUET_ASSIGN_OR_THROW(auto result, array.GetScalar(i));
  return std::static_pointer_cast<T>(result);
}

static bool sameTimestamp(const arrow::ChunkedArray &array)
{
  auto type = std::static_pointer_cast<arrow::TimestampType>(array.type());
  return type->unit() == arrow::TimeUnit::NANO && type->timezone() == "UTC";
}

static bool physical(
  const parquet::FileMetaData &meta, const char *field, parquet::Type::type carrier)
{
  for (int i = 0; i < meta.num_columns(); ++i) {
    const auto *col = meta.schema()->Column(i);
    if (col->name() == field) {
      if (col->physical_type() != carrier) return false;
      if (carrier == parquet::Type::FIXED_LEN_BYTE_ARRAY)
	return col->type_length() == 16;
      return true;
    }
  }
  return false;
}

static bool verifyAAPL(const char *source, const char *output)
{
  auto src = table(source).first;
  auto [dst, meta] = table(output);
  if (dst->num_columns() != 8 || src->num_rows() != 846 || dst->num_rows() != src->num_rows())
    return false;
  auto inTime = column(*src, "timestamp", arrow::Type::INT64);
  auto outTime = column(*dst, "timestamp", arrow::Type::TIMESTAMP);
  if (!sameTimestamp(*outTime) || !physical(*meta, "timestamp", parquet::Type::INT64) ||
      !physical(*meta, "trade_count", parquet::Type::INT64)) return false;
  auto inCount = column(*src, "trade_count", arrow::Type::INT64);
  auto outCount = column(*dst, "trade_count", arrow::Type::INT64);
  auto inSymbol = column(*src, "symbol", arrow::Type::STRING);
  auto outSymbol = column(*dst, "symbol", arrow::Type::STRING);
  std::vector<std::pair<int64_t, int64_t>> order;
  for (int64_t i = 0; i < src->num_rows(); ++i) {
    auto t = scalar<arrow::Int64Scalar>(*inTime, i);
    if (!t->is_valid) return false;
    order.emplace_back(t->value, i);
  }
  std::sort(order.begin(), order.end());
  for (int64_t i = 0; i < dst->num_rows(); ++i) {
    auto [expectedTime, index] = order[i];
    auto actual = scalar<arrow::TimestampScalar>(*outTime, i);
    auto in = scalar<arrow::Int64Scalar>(*inCount, index);
    auto out = scalar<arrow::Int64Scalar>(*outCount, i);
    auto symbol = scalar<arrow::StringScalar>(*outSymbol, i);
    if (!actual->is_valid || actual->value != expectedTime ||
	in->is_valid != out->is_valid || (in->is_valid && in->value != out->value) ||
	!symbol->is_valid || symbol->view() != "AAPL" ||
	!symbol->Equals(*scalar<arrow::StringScalar>(*inSymbol, index))) return false;
  }
  for (auto name : Prices) {
    auto in = column(*src, name, arrow::Type::DECIMAL128);
    auto out = column(*dst, name, arrow::Type::DECIMAL128);
    auto outType = std::static_pointer_cast<arrow::Decimal128Type>(out->type());
    auto inType = std::static_pointer_cast<arrow::Decimal128Type>(in->type());
    if (outType->precision() != 38 || outType->scale() != 18 ||
	!physical(*meta, name, parquet::Type::FIXED_LEN_BYTE_ARRAY)) return false;
    for (int64_t i = 0; i < dst->num_rows(); ++i) {
      auto a = scalar<arrow::Decimal128Scalar>(*in, order[i].second);
      auto b = scalar<arrow::Decimal128Scalar>(*out, i);
      if (a->is_valid != b->is_valid) return false;
      if (a->is_valid) {
	PARQUET_ASSIGN_OR_THROW(auto scaled, a->value.Rescale(inType->scale(), 18));
	if (scaled != b->value) return false;
      }
    }
  }
  return true;
}

using OutputRow = std::tuple<int64_t, bool, int64_t, bool, uint64_t>;

static bool checkOutput(
  const char *path, std::string_view id, const std::vector<OutputRow> &expected,
  bool constant)
{
  auto [data, meta] = table(path);
  if (data->num_rows() != int64_t(expected.size()) ||
      !physical(*meta, "timestamp", parquet::Type::INT64) ||
      !physical(*meta, "trade_count", parquet::Type::INT64) ||
      !physical(*meta, "price", parquet::Type::DOUBLE)) return false;
  auto symbol = column(*data, "symbol", arrow::Type::STRING);
  auto time = column(*data, "timestamp", arrow::Type::TIMESTAMP);
  auto count = column(*data, "trade_count", arrow::Type::INT64);
  auto price = column(*data, "price", arrow::Type::DOUBLE);
  if (!sameTimestamp(*time)) return false;
  auto currency = constant ? column(*data, "currency", arrow::Type::STRING) : nullptr;
  if (!constant && data->GetColumnByName("currency")) return false;
  std::vector<OutputRow> rows;
  int64_t previous = Epoch - 1;
  for (int64_t i = 0; i < data->num_rows(); ++i) {
    auto s = scalar<arrow::StringScalar>(*symbol, i);
    auto t = scalar<arrow::TimestampScalar>(*time, i);
    auto c = scalar<arrow::Int64Scalar>(*count, i);
    auto p = scalar<arrow::DoubleScalar>(*price, i);
    if (!s->is_valid || s->view() != id || !t->is_valid || t->value < previous)
      return false;
    previous = t->value;
    if (currency) {
      auto v = scalar<arrow::StringScalar>(*currency, i);
      if (!v->is_valid || v->view() != "USD") return false;
    }
    rows.emplace_back(t->value - Epoch, c->is_valid, c->is_valid ? c->value : 0,
      p->is_valid, p->is_valid ? std::bit_cast<uint64_t>(p->value) : 0);
  }
  std::sort(rows.begin(), rows.end());
  return rows == expected;
}

static bool verifyMixed(const char *aapl, const char *msft)
{
  using Limit = std::numeric_limits<int64_t>;
  auto bits = [](double n) { return std::bit_cast<uint64_t>(n); };
  return checkOutput(aapl, "AAPL", {
    {0, true, Limit::min(), true, bits(7.25)},
    {1, true, 3, true, bits(3.)},
    {1, true, 8, true, bits(8.)},
    {1, true, 8, true, bits(8.)},
    {2, true, Limit::max(), true, bits(-0.)},
    {3, false, 0, true, bits(9.)}
  }, true) && checkOutput(msft, "MSFT", {
    {0, true, 4, false, 0}, {1, true, 2, false, 0}, {2, true, 5, true, bits(12.)}
  }, true);
}

static bool checkNativePrice(const char *path)
{
  auto [data, meta] = table(path);
  auto close = column(*data, "close", arrow::Type::DECIMAL128);
  auto type = std::static_pointer_cast<arrow::Decimal128Type>(close->type());
  if (!physical(*meta, "close", parquet::Type::FIXED_LEN_BYTE_ARRAY) ||
      type->precision() != 38 || type->scale() != 18) return false;
  PARQUET_ASSIGN_OR_THROW(auto expected, arrow::Decimal128::FromString("123.450000000000000000"));
  auto first = scalar<arrow::Decimal128Scalar>(*close, 0);
  return first->is_valid && first->value == expected &&
    !scalar<arrow::Decimal128Scalar>(*close, 1)->is_valid;
}

static bool verifyNative(const char *withConstants, const char *noConstants)
{
  std::vector<OutputRow> rows{
    {0, true, 7, true, std::bit_cast<uint64_t>(-0.)}, {1, false, 0, false, 0}
  };
  return checkOutput(withConstants, "AAPL", rows, true) &&
    checkOutput(noConstants, "MSFT", rows, false) &&
    checkNativePrice(withConstants) && checkNativePrice(noConstants);
}

int main(int argc, char **argv)
{
  if (argc != 4) return 1;
  try {
    std::string_view op{argv[1]};
    if (op == "write") {
      write(argv[2], argv[3]);
      return 0;
    }
    if (op == "verify-aapl") return verifyAAPL(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-mixed") return verifyMixed(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-native") return verifyNative(argv[2], argv[3]) ? 0 : 1;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
  }
  return 1;
}
