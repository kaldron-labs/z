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
#include <parquet/column_page.h>
#include <parquet/column_reader.h>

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

static auto table(const char *path, int64_t *size = nullptr)
{
  PARQUET_ASSIGN_OR_THROW(auto input, arrow::io::ReadableFile::Open(path));
  if (size) { PARQUET_ASSIGN_OR_THROW(*size, input->GetSize()); }
  PARQUET_ASSIGN_OR_THROW(auto reader, parquet::arrow::OpenFile(input,
    arrow::default_memory_pool()));
  std::shared_ptr<arrow::Table> data;
  PARQUET_THROW_NOT_OK(reader->ReadTable(&data));
  return std::pair{data, reader->parquet_reader()->metadata()};
}

static bool pages(
  parquet::ParquetFileReader &reader, int group, int index, bool dictionary, int rows)
{
  auto stream = reader.RowGroup(group)->GetColumnPageReader(index);
  auto page = stream->NextPage();
  if (dictionary) {
    if (!page || page->type() != parquet::PageType::DICTIONARY_PAGE) return false;
    auto dict = std::static_pointer_cast<parquet::DictionaryPage>(page);
    if (dict->num_values() < 0 || dict->num_values() > rows ||
	(dict->encoding() != parquet::Encoding::PLAIN &&
	 dict->encoding() != parquet::Encoding::PLAIN_DICTIONARY)) return false;
    page = stream->NextPage();
  }
  if (!page || page->type() != parquet::PageType::DATA_PAGE) return false;
  auto data = std::static_pointer_cast<parquet::DataPage>(page);
  auto encoding = data->encoding();
  if (dictionary ? encoding != parquet::Encoding::RLE_DICTIONARY &&
      encoding != parquet::Encoding::PLAIN_DICTIONARY : encoding != parquet::Encoding::PLAIN)
    return false;
  return data->num_values() == rows && !stream->NextPage();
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
  const Row initial[] = {
    {"AAPL", "USD", 0, 1, 1.},
    {"MSFT", "USD", 0, 1, 1.},
    {"MSFT", "USD", 1, 2, 2.},
  };
  const Row append[] = {
    {"AAPL", "USD", 3, 3, 3.},
    {"MSFT", "USD", 4, 4, 4.},
    {"AAPL", "USD", 5, 5, 5.},
    {"MSFT", "USD", 6, 6, 6.},
  };
  const Row crossed[] = {
    {"AAPL", "USD", 10, 10, 10.},
    {"AAPL", "USD", 5, 5, 5.},
    {"MSFT", "USD", 15, 15, 15.},
    {"AAPL", "USD", 20, 20, 20.},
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
  bool isLate = name == "late", numeric = name == "numeric";
  auto rows = base;
  auto length = std::size(base);
  if (isLate) {
    rows = late;
    length = std::size(late);
  } else if (name == "initial") {
    rows = initial;
    length = std::size(initial);
  } else if (name == "part" || name == "append") {
    rows = append;
    length = name == "part" ? 2 : std::size(append);
  } else if (name == "crossed") {
    rows = crossed;
    length = std::size(crossed);
  } else if (name == "bad") {
    rows = bad;
    length = std::size(bad);
  } else if (name == "conflict") {
    rows = conflict;
    length = std::size(conflict);
  } else if (name != "base" && !numeric) {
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
  auto output = isLate ?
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
  auto codec = isLate ? parquet::Compression::SNAPPY : parquet::Compression::LZ4;
  parquet::WriterProperties::Builder builder;
  builder.compression(codec)->data_page_version(parquet::ParquetDataPageVersion::V1);
  if (numeric) builder.enable_dictionary();
  else builder.disable_dictionary()->enable_dictionary("symbol");
  auto props = builder.build();
  PARQUET_THROW_NOT_OK(parquet::arrow::WriteTable(*output, arrow::default_memory_pool(),
    sink, 2, props));
  PARQUET_THROW_NOT_OK(sink->Close());

  PARQUET_ASSIGN_OR_THROW(auto input, arrow::io::ReadableFile::Open(path));
  auto reader = parquet::ParquetFileReader::Open(input);
  auto meta = reader->metadata();
  int groups = meta->num_row_groups(), cols = meta->num_columns();
  int symbolCol = meta->schema()->ColumnIndex("symbol");
  if (groups != ((output->num_rows() + 1)>>1) || symbolCol < 0)
    throw parquet::ParquetException("unexpected fixture row groups or missing symbol");
  for (int i = 0; i < groups; ++i) {
    auto group = meta->RowGroup(i);
    for (int j = 0; j < cols; ++j) {
      auto chunk = group->ColumnChunk(j);
      bool dictionary = numeric || j == symbolCol;
      if (chunk->compression() != codec || chunk->has_dictionary_page() != dictionary ||
	  !pages(*reader, i, j, dictionary, group->num_rows()))
	throw parquet::ParquetException("unexpected fixture codec or dictionary");
    }
  }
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
  return rows == expected;
}

static bool verifyMixed(const char *aapl, const char *msft)
{
  using Limit = std::numeric_limits<int64_t>;
  auto bits = [](double n) { return std::bit_cast<uint64_t>(n); };
  return checkOutput(aapl, "AAPL", {
    {0, false, 0, true, bits(7.25)},
    {1, true, 8, true, bits(8.)},
    {1, true, 8, true, bits(8.)},
    {1, true, 3, true, bits(3.)},
    {2, true, Limit::max(), true, bits(-0.)},
    {3, false, 0, true, bits(9.)}
  }, true) && checkOutput(msft, "MSFT", {
    {0, true, 4, false, 0}, {1, true, 2, false, 0}, {2, true, 5, true, bits(12.)}
  }, true);
}

static bool verifyNumeric(const char *aapl, const char *msft)
{
  return checkOutput(aapl, "AAPL", {
    {0, false, 0, true, std::bit_cast<uint64_t>(7.25)},
    {2, true, INT64_MAX, true, std::bit_cast<uint64_t>(-0.)}
  }, true) && checkOutput(msft, "MSFT", {
    {0, true, 4, false, 0}, {1, true, 2, false, 0}
  }, true);
}

static bool verifyBoundary(const char *path, std::string_view name)
{
  auto [data, meta] = table(path);
  bool clamp = name == "low.pq";
  auto time = column(*data, "timestamp", arrow::Type::TIMESTAMP);
  auto count = column(*data, "trade_count", arrow::Type::INT32);
  auto fixed = column(*data, "fixed", arrow::Type::INT64);
  auto price = column(*data, "price", arrow::Type::DOUBLE);
  auto close = column(*data, "close", arrow::Type::DECIMAL128);
  if (data->num_rows() != 1025 || !sameTimestamp(*time) ||
      data->schema()->GetFieldByName("timestamp")->nullable() ||
      meta->num_row_groups() != 2) return false;
  auto file = parquet::ParquetFileReader::OpenFile(path, false);
  for (int group = 0; group < 2; ++group)
    for (int i = 0; i < 6; ++i) {
      auto chunk = meta->RowGroup(group)->ColumnChunk(i);
      bool dictionary = !group && (i != 1 || clamp);
      if (chunk->has_dictionary_page() != dictionary ||
	  !pages(*file, group, i, dictionary, group ? 1 : 1024)) return false;
    }
  PARQUET_ASSIGN_OR_THROW(auto expected, arrow::Decimal128::FromString("1.250000000000000000"));
  for (int i = 0; i < 1025; ++i) {
    auto t = scalar<arrow::TimestampScalar>(*time, i);
    auto a = scalar<arrow::Int32Scalar>(*count, i);
    auto b = scalar<arrow::Int64Scalar>(*fixed, i);
    auto p = scalar<arrow::DoubleScalar>(*price, i);
    auto c = scalar<arrow::Decimal128Scalar>(*close, i);
    if (!t->is_valid || t->value != INT64_MAX || a->is_valid != (clamp || i) ||
	b->is_valid != clamp || (b->is_valid && b->value != -INT64_MAX) ||
	(a->is_valid && a->value != (i ? 7 : INT32_MAX)) ||
	!p->is_valid || std::bit_cast<uint64_t>(p->value) !=
	  std::bit_cast<uint64_t>(i & 1 ? 0. : -0.) ||
	!c->is_valid || c->value != expected) return false;
  }
  return true;
}

static bool verifyWide(const char *path, std::string_view name)
{
  auto [data, meta] = table(path);
  bool clamp = name == "clamp.pq" || name == "many.pq";
  auto rows = name == "many.pq" || name == "none.pq" ? 1026 : 3;
  auto time = column(*data, "timestamp", arrow::Type::TIMESTAMP);
  // Three 8-byte PLAIN labels tie a 13-byte dictionary header, an
  // 8-byte entry and a 3-byte index stream. Both data headers are 17 bytes.
  if (rows == 3) {
    auto id = meta->RowGroup(0)->ColumnChunk(0);
    if (id->has_dictionary_page() || id->total_compressed_size() != 41) return false;
  }
  auto value = column(*data, "value", arrow::Type::INT64);
  auto size = column(*data, "size", arrow::Type::UINT64);
  if (data->num_rows() != rows || !sameTimestamp(*time) ||
      data->schema()->GetFieldByName("timestamp")->nullable() ||
      !data->schema()->GetFieldByName("value")->nullable() ||
      !data->schema()->GetFieldByName("size")->nullable()) return false;
  for (int i = 0; i < rows; ++i) {
    auto t = scalar<arrow::TimestampScalar>(*time, i);
    auto a = scalar<arrow::Int64Scalar>(*value, i);
    auto b = scalar<arrow::UInt64Scalar>(*size, i);
    bool present = clamp || i % 3 == 2;
    if (!t->is_valid || t->value != Epoch + i ||
	a->is_valid != present || b->is_valid != (present && i % 3 != 1) ||
	(a->is_valid && a->value != (i % 3 == 1 ? INT64_MAX : -INT64_MAX)) ||
	(b->is_valid && b->value != UINT64_MAX - 1)) return false;
  }
  return true;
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

static bool checkChunks(
  const parquet::FileMetaData &meta, int64_t size, parquet::Compression::type codec,
  parquet::ParquetFileReader &reader)
{
  if (meta.num_row_groups() != 3 || meta.num_rows() != 2049 || meta.num_columns() != 6)
    return false;
  int64_t offset = 4; // PAR1
  bool raw = codec == parquet::Compression::UNCOMPRESSED, grew = false;
  for (int i = 0; i < 3; ++i) {
    auto group = meta.RowGroup(i);
    int rows = i == 2 ? 1 : 1024;
    if (group->num_rows() != rows || group->num_columns() != 6) return false;
    int64_t total = 0;
    for (int j = 0; j < 6; ++j) {
      auto chunk = group->ColumnChunk(j);
      auto stored = chunk->total_compressed_size();
      auto expanded = chunk->total_uncompressed_size();
      bool dictionary = chunk->has_dictionary_page();
      auto &encodings = chunk->encodings();
      bool marked = std::find(encodings.begin(), encodings.end(),
	parquet::Encoding::RLE_DICTIONARY) != encodings.end();
      if (!pages(reader, i, j, dictionary, rows) || dictionary != marked ||
	  (rows == 1 && dictionary) || ((j == 2 || j == 3 || j == 5) && dictionary) ||
	  (raw && rows > 1 && j < 2 && !dictionary) ||
	  (dictionary ? chunk->dictionary_page_offset() != offset ||
	    chunk->data_page_offset() <= offset || chunk->data_page_offset() >= offset + stored :
	    chunk->data_page_offset() != offset) ||
	  chunk->compression() != codec || chunk->num_values() != rows ||
	  stored <= 0 || expanded <= 0 || (raw && stored != expanded)) return false;
      if (rows == 1 && stored > expanded) grew = true;
      offset += stored;
      total += expanded;
    }
    if (total != group->total_byte_size()) return false;
  }
  return (raw || grew) && offset == size - meta.size() - 8; // footer length and PAR1
}

static bool verifyCodec(const char *path, std::string_view name)
{
  using Codec = parquet::Compression;
  Codec::type codec;
  if (name == "Raw") codec = Codec::UNCOMPRESSED;
  else if (name == "Snappy") codec = Codec::SNAPPY;
  else if (name == "Zstd") codec = Codec::ZSTD;
  else if (name == "Lz4") codec = Codec::LZ4;
  else return false;
  int64_t size;
  auto [data, meta] = table(path, &size);
  auto file = parquet::ParquetFileReader::OpenFile(path, false);
  if (!checkChunks(*meta, size, codec, *file)) return false;
  auto expected = arrow::schema({
    arrow::field("symbol", arrow::utf8(), false),
    arrow::field("currency", arrow::utf8()),
    arrow::field("timestamp", arrow::timestamp(arrow::TimeUnit::NANO, "UTC"), false),
    arrow::field("trade_count", arrow::int64()),
    arrow::field("price", arrow::float64()),
    arrow::field("close", arrow::decimal128(38, 18))
  });
  if (!data->schema()->Equals(*expected)) return false;
  arrow::TableBatchReader reader{*data};
  int64_t row = 0;
  for (;;) {
    PARQUET_ASSIGN_OR_THROW(auto batch, reader.Next());
    if (!batch) break;
    auto symbol = std::static_pointer_cast<arrow::StringArray>(batch->column(0));
    auto currency = std::static_pointer_cast<arrow::StringArray>(batch->column(1));
    auto time = std::static_pointer_cast<arrow::TimestampArray>(batch->column(2));
    auto count = std::static_pointer_cast<arrow::Int64Array>(batch->column(3));
    auto price = std::static_pointer_cast<arrow::DoubleArray>(batch->column(4));
    auto rows = batch->num_rows();
    if (symbol->null_count() || currency->null_count() || time->null_count() ||
	count->null_count() || batch->column(5)->null_count() != rows) return false;
    for (int64_t i = 0; i < rows; ++i, ++row) {
      auto trades = int64_t(uint64_t(row + 1) * 0x9e3779b97f4a7c15ULL);
      if (symbol->GetView(i) != "CODEC" || currency->GetView(i) != "USD" ||
	  time->Value(i) != Epoch + row || count->Value(i) != trades ||
	  price->IsNull(i) != bool(row & 1)) return false;
      if (row & 1) continue;
      double value = (row & 3) ? double(row) : -0.;
      if (std::bit_cast<uint64_t>(price->Value(i)) != std::bit_cast<uint64_t>(value))
	return false;
    }
  }
  return row == 2049;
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
    if (op == "verify-boundary") return verifyBoundary(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-wide") return verifyWide(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-numeric") return verifyNumeric(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-aapl") return verifyAAPL(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-mixed") return verifyMixed(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-native") return verifyNative(argv[2], argv[3]) ? 0 : 1;
    if (op == "verify-codec") return verifyCodec(argv[2], argv[3]) ? 0 : 1;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
  }
  return 1;
}
