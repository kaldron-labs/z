//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

// Private batch storage and layout operations.

#ifndef Zarrow__HH
#define Zarrow__HH

#include <string.h>

#include "Zarrow.hh"

namespace Zarrow {

namespace Error {
  enum { Invalid, Unsupported, Overflow, Codec, Cancelled, IO };
}

ZeException error(int kind, const char *op, const char *msg, uint64_t at = uint64_t(-1));

struct Allocation {
  ZmRef<ZmPolymorph>	owner;
  ZuSpan<uint8_t>	bytes;

  Buffer view() const { return Buffer{bytes, owner}; }
};

Allocation allocate(unsigned heap, uint64_t length);
Buffer copy(unsigned heap, ZuBSpan bytes);
bool utf8(ZuBSpan bytes);
unsigned width(int type);
unsigned alignment(int type);

inline bool range(uint64_t size, uint64_t start, uint64_t length) {
  return start <= size && length <= size - start;
}

inline ZuBSpan subspan(ZuBSpan bytes, uint64_t start, uint64_t length) {
  return {start ? bytes.data() + start : bytes.data(), length};
}

template <typename T> T load(const uint8_t *data) {
  T value;
  memcpy(&value, data, sizeof(T));
  return value;
}

} // Zarrow

#endif /* Zarrow__HH */
