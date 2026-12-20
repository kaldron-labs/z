// Independent Apache Arrow IPC peer.

#include <cstdint>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <string_view>

#include <arrow/api.h>
#include <arrow/io/api.h>
#include <arrow/ipc/api.h>
#include <arrow/util/compression.h>
#include <arrow/util/config.h>

using arrow::Status;

static arrow::Compression::type codec(std::string_view name)
{
  if (name == "zstd") return arrow::Compression::ZSTD;
  if (name == "lz4") return arrow::Compression::LZ4_FRAME;
  return arrow::Compression::UNCOMPRESSED;
}

static arrow::Result<std::shared_ptr<arrow::RecordBatch>> make()
{
  arrow::Int32Builder prices;
  arrow::Int8Builder indices;
  arrow::LargeStringBuilder labels;
  arrow::StringBuilder payload;
  arrow::FloatBuilder rate;
  arrow::BooleanBuilder truth;
  arrow::UInt8Builder bytes;
  arrow::Int64Builder numeric;
  auto duration = arrow::duration(arrow::TimeUnit::NANO);
  arrow::DurationBuilder elapsed{duration, arrow::default_memory_pool()};
  auto timestamp = arrow::timestamp(arrow::TimeUnit::MILLI);
  arrow::TimestampBuilder time{timestamp, arrow::default_memory_pool()};

  ARROW_RETURN_NOT_OK(prices.AppendValues({95, std::numeric_limits<int32_t>::min(), 97}));
  ARROW_RETURN_NOT_OK(indices.Append(0));
  ARROW_RETURN_NOT_OK(indices.Append(1)); // A valid index whose label normalizes to null.
  ARROW_RETURN_NOT_OK(indices.Append(2));
  ARROW_RETURN_NOT_OK(labels.Append("XNAS"));
  ARROW_RETURN_NOT_OK(labels.Append(""));
  ARROW_RETURN_NOT_OK(labels.Append("BATS"));
  ARROW_RETURN_NOT_OK(payload.Append(std::string(4096, 'x')));
  ARROW_RETURN_NOT_OK(payload.AppendNull());
  ARROW_RETURN_NOT_OK(payload.Append("tail"));
  ARROW_RETURN_NOT_OK(rate.AppendValues({-0.0f, std::numeric_limits<float>::quiet_NaN(), 1.5f}));
  ARROW_RETURN_NOT_OK(time.AppendValues({-100, 0, 1100}));

  ARROW_RETURN_NOT_OK(truth.Append(false));
  ARROW_RETURN_NOT_OK(truth.AppendNull());
  ARROW_RETURN_NOT_OK(truth.Append(true));
  ARROW_RETURN_NOT_OK(bytes.Append(2));
  ARROW_RETURN_NOT_OK(bytes.AppendNull());
  ARROW_RETURN_NOT_OK(bytes.Append(254));
  ARROW_RETURN_NOT_OK(elapsed.Append(-1));
  ARROW_RETURN_NOT_OK(elapsed.AppendNull());
  ARROW_RETURN_NOT_OK(elapsed.Append(321));
  ARROW_RETURN_NOT_OK(numeric.Append(-1));
  ARROW_RETURN_NOT_OK(numeric.AppendNull());
  ARROW_RETURN_NOT_OK(numeric.Append(321));
  ARROW_ASSIGN_OR_RAISE(auto flag, truth.Finish());
  ARROW_ASSIGN_OR_RAISE(auto octet, bytes.Finish());
  ARROW_ASSIGN_OR_RAISE(auto dt, elapsed.Finish());
  ARROW_ASSIGN_OR_RAISE(auto value, numeric.Finish());
  ARROW_ASSIGN_OR_RAISE(auto price, prices.Finish());
  ARROW_ASSIGN_OR_RAISE(auto idx, indices.Finish());
  ARROW_ASSIGN_OR_RAISE(auto dictionary, labels.Finish());
  ARROW_ASSIGN_OR_RAISE(auto text, payload.Finish());
  ARROW_ASSIGN_OR_RAISE(auto fp, rate.Finish());
  ARROW_ASSIGN_OR_RAISE(auto ts, time.Finish());
  auto dictType = arrow::dictionary(arrow::int8(), arrow::large_utf8());
  ARROW_ASSIGN_OR_RAISE(auto venue,
    arrow::DictionaryArray::FromArrays(dictType, idx, dictionary));
  auto schema = arrow::schema({arrow::field("price", arrow::int32(), false),
    arrow::field("venue", dictType), arrow::field("payload", arrow::utf8()),
    arrow::field("rate", arrow::float32()), arrow::field("time", timestamp),
    arrow::field("elapsed", duration), arrow::field("flag", arrow::boolean()),
    arrow::field("octet", arrow::uint8()), arrow::field("value", arrow::int64())});
  return arrow::RecordBatch::Make(schema, 3,
    {price, venue, text, fp, ts, dt, flag, octet, value});
}

static Status write(bool file, std::string_view mode, const char *path)
{
  ARROW_ASSIGN_OR_RAISE(auto batch, make());
  ARROW_ASSIGN_OR_RAISE(auto output, arrow::io::FileOutputStream::Open(path));
  auto options = arrow::ipc::IpcWriteOptions::Defaults();
  auto kind = codec(mode);
  if (kind != arrow::Compression::UNCOMPRESSED) {
    ARROW_ASSIGN_OR_RAISE(auto selected, arrow::util::Codec::Create(kind));
    options.codec = std::move(selected);
    options.min_space_savings = 0.1;
  }
  auto opened = file ? arrow::ipc::MakeFileWriter(output, batch->schema(), options) :
    arrow::ipc::MakeStreamWriter(output, batch->schema(), options);
  ARROW_ASSIGN_OR_RAISE(auto writer, std::move(opened));
  ARROW_RETURN_NOT_OK(writer->WriteRecordBatch(*batch));
  ARROW_RETURN_NOT_OK(writer->WriteRecordBatch(*batch));
  ARROW_RETURN_NOT_OK(writer->Close());
  return output->Close();
}

static Status checkBatch(const arrow::RecordBatch &batch)
{
  ARROW_RETURN_NOT_OK(batch.ValidateFull());
  if (batch.num_rows() != 3 || batch.num_columns() != 9)
    return Status::Invalid("batch dimensions");
  auto schema = batch.schema();
  auto dt = arrow::dictionary(arrow::int8(), arrow::utf8());
  auto ts = arrow::timestamp(arrow::TimeUnit::NANO, "UTC");
  if (!schema->field(0)->type()->Equals(arrow::int32()) ||
      !schema->field(1)->type()->Equals(dt) || !schema->field(2)->type()->Equals(arrow::utf8()) ||
      !schema->field(3)->type()->Equals(arrow::float64()) ||
      !schema->field(4)->type()->Equals(ts) ||
      !schema->field(5)->type()->Equals(arrow::duration(arrow::TimeUnit::NANO)) ||
      !schema->field(6)->type()->Equals(arrow::boolean()) ||
      !schema->field(7)->type()->Equals(arrow::uint8()) ||
      !schema->field(8)->type()->Equals(arrow::int64()))
    return Status::Invalid("canonical schema");
  auto prices = std::static_pointer_cast<arrow::Int32Array>(batch.column(0));
  auto dict = std::static_pointer_cast<arrow::DictionaryArray>(batch.column(1));
  auto labels = std::static_pointer_cast<arrow::StringArray>(dict->dictionary());
  auto text = std::static_pointer_cast<arrow::StringArray>(batch.column(2));
  auto fp = std::static_pointer_cast<arrow::DoubleArray>(batch.column(3));
  auto time = std::static_pointer_cast<arrow::TimestampArray>(batch.column(4));
  auto elapsed = std::static_pointer_cast<arrow::DurationArray>(batch.column(5));
  auto flag = std::static_pointer_cast<arrow::BooleanArray>(batch.column(6));
  auto octet = std::static_pointer_cast<arrow::UInt8Array>(batch.column(7));
  auto value = std::static_pointer_cast<arrow::Int64Array>(batch.column(8));
  for (int col = 5; col < 9; ++col)
    if (batch.column(col)->null_count() != 1 || !batch.column(col)->IsNull(1))
      return Status::Invalid("validity");
  if (elapsed->Value(0) != -1 || elapsed->Value(2) != 321 ||
      flag->Value(0) || !flag->Value(2) || octet->Value(0) != 2 || octet->Value(2) != 254 ||
      value->Value(0) != -1 || value->Value(2) != 321)
    return Status::Invalid("normalized values");
  if (prices->Value(0) != 95 || !prices->IsNull(1) || prices->Value(2) != 97 ||
      !dict->IsNull(1) || labels->GetView(dict->GetValueIndex(0)) != "XNAS" ||
      labels->GetView(dict->GetValueIndex(2)) != "BATS" || !labels->IsNull(1) ||
      text->GetView(0) != std::string(4096, 'x') || !text->IsNull(1) ||
      text->GetView(2) != "tail" || !std::signbit(fp->Value(0)) || !fp->IsNull(1) ||
      fp->Value(2) != 1.5 || time->Value(0) != -100000000 || time->Value(2) != 1100000000)
    return Status::Invalid("canonical values");
  return Status::OK();
}

template <typename T> static T read(const uint8_t *p)
{
  T value;
  std::memcpy(&value, p, sizeof(value));
  return value;
}

static const uint8_t *slot(const uint8_t *table, unsigned id)
{
  auto vtable = table - read<int32_t>(table);
  auto slot = 4 + 2*id;
  if (slot >= read<uint16_t>(vtable)) return nullptr;
  auto offset = read<uint16_t>(vtable + slot);
  return offset ? table + offset : nullptr;
}

static const uint8_t *follow(const uint8_t *offset)
{
  return offset ? offset + read<uint32_t>(offset) : nullptr;
}

// Called after Arrow has independently validated and decoded the messages.
static Status checkCodec(arrow::io::ReadableFile &input, std::string_view mode)
{
  ARROW_RETURN_NOT_OK(input.Seek(0));
  ARROW_ASSIGN_OR_RAISE(auto ods, input.Read(6));
  bool file = ods->ToString() == "ARROW1";
  ARROW_RETURN_NOT_OK(input.Seek(file ? 8 : 0));
  bool packed = false, raw = false;
  for (;;) {
    ARROW_ASSIGN_OR_RAISE(auto msg, arrow::ipc::ReadMessage(&input));
    if (!msg) break;
    if (msg->type() != arrow::ipc::MessageType::RECORD_BATCH &&
	msg->type() != arrow::ipc::MessageType::DICTIONARY_BATCH) continue;
    auto table = follow(msg->metadata()->data());
    auto record = follow(slot(table, 2));
    if (msg->type() == arrow::ipc::MessageType::DICTIONARY_BATCH)
      record = follow(slot(record, 1));
    auto comp = follow(slot(record, 3));
    if (mode == "plain") {
      if (comp) return Status::Invalid("unexpected compression metadata");
      continue;
    }
    if (!comp) return Status::Invalid("missing compression metadata");
    auto kind = slot(comp, 0);
    if ((kind ? *kind : 0) != (mode == "zstd" ? 1 : 0))
      return Status::Invalid("wrong codec tag");
    auto vector = follow(slot(record, 2));
    auto count = read<uint32_t>(vector);
    for (uint32_t i = 0; i < count; ++i) {
      auto p = vector + 4 + i*16;
      auto offset = read<int64_t>(p), len = read<int64_t>(p + 8);
      if (!len) continue;
      auto body = msg->body();
      if (!body || offset < 0 || len < 8 || offset > body->size() - len)
	return Status::Invalid("compressed buffer extent");
      auto prefix = read<int64_t>(body->data() + offset);
      packed |= prefix > 0;
      raw |= prefix == -1;
    }
  }
  if (mode != "plain" && (!packed || !raw))
    return Status::Invalid("expected both compressed and fallback buffers");
  return Status::OK();
}

static Status check(bool file, std::string_view mode, const char *path)
{
  ARROW_ASSIGN_OR_RAISE(auto input, arrow::io::ReadableFile::Open(path));
  if (file) {
    ARROW_ASSIGN_OR_RAISE(auto reader, arrow::ipc::RecordBatchFileReader::Open(input));
    if (reader->num_record_batches() != 2) return Status::Invalid("file batch count");
    ARROW_ASSIGN_OR_RAISE(auto batch, reader->ReadRecordBatch(1));
    ARROW_RETURN_NOT_OK(checkBatch(*batch));
  } else {
    ARROW_ASSIGN_OR_RAISE(auto reader, arrow::ipc::RecordBatchStreamReader::Open(input));
    for (unsigned i = 0; i < 2; ++i) {
      ARROW_ASSIGN_OR_RAISE(auto batch, reader->Next());
      if (!batch) return Status::Invalid("stream EOF");
      ARROW_RETURN_NOT_OK(checkBatch(*batch));
    }
    ARROW_ASSIGN_OR_RAISE(auto extra, reader->Next());
    if (extra) return Status::Invalid("stream batch count");
  }
  return checkCodec(*input, mode);
}

int main(int argc, char **argv)
{
  if (argc == 2 && std::string_view(argv[1]) == "version") {
    std::cout << ARROW_VERSION_STRING << " lz4="
      << arrow::util::Codec::IsAvailable(arrow::Compression::LZ4_FRAME) << " zstd="
      << arrow::util::Codec::IsAvailable(arrow::Compression::ZSTD) << '\n';
    return 0;
  }
  if (argc != 5) return 2;
  auto action = std::string_view(argv[1]);
  auto format = std::string_view(argv[2]);
  if (format != "file" && format != "stream") return 2;
  auto mode = std::string_view(argv[3]);
  if (mode != "plain" && mode != "lz4" && mode != "zstd") return 2;
  Status status;
  if (action == "write") status = write(format == "file", mode, argv[4]);
  else if (action == "check") status = check(format == "file", mode, argv[4]);
  else return 2;
  if (status.ok()) return 0;
  std::cerr << status << '\n';
  return 1;
}
