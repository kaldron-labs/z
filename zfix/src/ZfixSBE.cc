//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZfixSBE.hh>

namespace ZfixSBE::Detail {

template <typename Word>
static uint64_t readWord(const uint8_t *p, const HeaderSlot &slot) {
  return slot.order == ByteOrder::Big ?
    read<Word, ByteOrder::Big>(p) : read<Word, ByteOrder::Little>(p);
}

static uint64_t readSlot(const uint8_t *data, const HeaderSlot &slot) {
  if (!slot.width) return 0;
  auto p = data + slot.offset;
  switch (slot.width) {
    case 1: return *p;
    case 2: return readWord<uint16_t>(p, slot);
    case 4: return readWord<uint32_t>(p, slot);
    default: return readWord<uint64_t>(p, slot);
  }
}

template <typename Word>
static void writeWord(uint8_t *p, const HeaderSlot &slot, uint64_t value) {
  if (slot.order == ByteOrder::Big) write<Word, ByteOrder::Big>(p, Word(value));
  else write<Word, ByteOrder::Little>(p, Word(value));
}

static bool writeSlot(uint8_t *data, const HeaderSlot &slot, uint64_t value) {
  if (!slot.width) return !value;
  if (slot.width < 8 && value >= (uint64_t(1) << (slot.width << 3))) return false;
  auto p = data + slot.offset;
  switch (slot.width) {
    case 1: *p = uint8_t(value); break;
    case 2: writeWord<uint16_t>(p, slot, value); break;
    case 4: writeWord<uint32_t>(p, slot, value); break;
    default: writeWord<uint64_t>(p, slot, value); break;
  }
  return true;
}

Result readHeader(ZuBSpan input, uint64_t length,
  const HeaderSlot *slot, HeaderValues &header)
{
  if (input.length() < length) return {Status::Truncated, input.length(), 0};
  const auto p = input.data();
  header = {
    readSlot(p, slot[HeaderMember::BlockLength]),
    readSlot(p, slot[HeaderMember::TemplateID]),
    readSlot(p, slot[HeaderMember::SchemaID]),
    readSlot(p, slot[HeaderMember::Version]),
    readSlot(p, slot[HeaderMember::NumGroups]),
    readSlot(p, slot[HeaderMember::NumVarData])
  };
  return {Status::OK, 0, length};
}

Result writeHeader(ZuSpan<uint8_t> output, uint64_t length,
  const HeaderSlot *slot, const HeaderValues &header)
{
  if (output.length() < length) return {Status::Capacity, output.length(), 0};
  uint64_t values[] = {
    header.blockLength, header.templateID, header.schemaID,
    header.version, header.numGroups, header.numVarData
  };
  auto p = output.data();
  for (unsigned i = 0; i < HeaderMember::N; ++i)
    if (!writeSlot(p, slot[i], values[i])) return {Status::Range, slot[i].offset, 0};
  return {Status::OK, 0, length};
}

Result inspectFrame(ZuBSpan input, uint64_t headerLength, uint64_t cap,
  const HeaderSlot *headerSlots, const FrameSlots &slots, FrameInfo &info)
{
  info = {};
  HeaderValues header;
  auto result = readHeader(input, headerLength, headerSlots, header);
  if (!result) return result;
  if (slots.encoding.width && readSlot(input.data(), slots.encoding) != slots.encodingID)
    return {Status::Encoding, slots.encoding.offset, 0};
  uint64_t blockOffset = headerSlots[HeaderMember::BlockLength].offset;
  if (header.blockLength > UINT64_MAX - headerLength)
    return {Status::FrameLength, blockOffset, 0};
  uint64_t fixed = headerLength + header.blockLength;
  uint64_t total = fixed;
  if (slots.length.width) {
    total = readSlot(input.data(), slots.length);
    if (slots.exclusive) {
      if (total > UINT64_MAX - slots.prefix)
	return {Status::FrameLength, slots.length.offset, 0};
      total += slots.prefix;
    }
    if (total < fixed) return {Status::FrameLength, slots.length.offset, 0};
  } else if (header.numGroups || header.numVarData) {
    auto member = header.numGroups ? HeaderMember::NumGroups : HeaderMember::NumVarData;
    return {Status::UnsupportedLayout, headerSlots[member].offset, 0};
  }
  if (total > cap)
    return {Status::FrameLength, slots.length.width ? slots.length.offset : blockOffset, 0};
  info = {header, total};
  return {Status::OK, 0, total};
}

Result stampFrame(ZuSpan<uint8_t> output, uint64_t total, const FrameSlots &slots)
{
  if (output.length() < total) return {Status::Capacity, output.length(), 0};
  if (slots.prefix) {
    auto p = output.data();
    memset(p, 0, slots.prefix);
    if (slots.length.width &&
	!writeSlot(p, slots.length, total - (slots.exclusive ? slots.prefix : 0)))
      return {Status::Range, slots.length.offset, 0};
    if (!writeSlot(p, slots.encoding, slots.encodingID))
      return {Status::Range, slots.encoding.offset, 0};
  }
  return {Status::OK, 0, total};
}

} // ZfixSBE::Detail
