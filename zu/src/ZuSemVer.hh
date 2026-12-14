//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z_VERSION packs major.minor.patch into bits 62..42, 41..21 and 20..0.
// Numeric inputs retain the low 21 bits of each part. Text rejects overflow.
// Prerelease and build metadata are not represented.

#ifndef ZuSemVer_HH
#define ZuSemVer_HH

#ifndef ZuLib_HH
#include <zof/ZuLib.hh>
#endif

#include <zof/ZuBox.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuHash.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuTraits.hh>

class ZuSemVer {
public:
  enum { Bits = 21, Mask = (1U<<Bits) - 1 };
  static constexpr uint64_t ValueMask = (uint64_t(1)<<(3 * Bits)) - 1;

  constexpr ZuSemVer() = default;
  constexpr explicit ZuSemVer(uint64_t value) : m_value{value & ValueMask} { }
  constexpr ZuSemVer(unsigned major, unsigned minor, unsigned patch) :
    m_value{(uint64_t(major & Mask)<<(2 * Bits)) |
	    (uint64_t(minor & Mask)<<Bits) | (patch & Mask)} { }

  template <typename S, ZuMatchString<S, int> = 0>
  ZuSemVer(const S &s) { scan(s); }
  template <typename S, ZuMatchString<S, int> = 0>
  ZuSemVer &operator =(const S &s) { scan(s); return *this; }

  constexpr explicit operator uint64_t() const { return m_value; }
  constexpr uint64_t value() const { return m_value; }
  constexpr void value(uint64_t v) { m_value = v & ValueMask; }
  constexpr unsigned major() const { return m_value>>(2 * Bits); }
  constexpr unsigned minor() const { return (m_value>>Bits) & Mask; }
  constexpr unsigned patch() const { return m_value & Mask; }

  // Returns the consumed length, or zero on failure (leaving the value intact).
  unsigned scan(ZuCSpan s) {
    unsigned pos = 0;
    uint64_t value = 0;
    for (unsigned part = 0; part < 3; ++part) {
      unsigned v = 0, begin = pos;
      while (pos < s.length()) {
	unsigned digit = unsigned(s[pos] - '0');
	if (digit > 9) break;
	v = v * 10U + digit;
	if (v > Mask) return 0;
	++pos;
      }
      if (pos == begin) return 0;
      value = (value<<Bits) | v;
      if (part < 2 && (pos == s.length() || s[pos++] != '.')) return 0;
    }
    m_value = value;
    return pos;
  }

  template <typename S> void print(S &s) const {
    s << ZuBoxed(major()) << '.' << ZuBoxed(minor()) << '.' << ZuBoxed(patch());
  }

  bool equals(const ZuSemVer &v) const { return m_value == v.m_value; }
  int cmp(const ZuSemVer &v) const { return ZuCompare(m_value, v.m_value); }
  friend bool operator ==(const ZuSemVer &l, const ZuSemVer &r) {
    return l.equals(r);
  }
  friend int operator <=>(const ZuSemVer &l, const ZuSemVer &r) {
    return l.cmp(r);
  }
  uint32_t hash() const { return ZuHash<uint64_t>::hash(m_value); }

  struct Traits : public ZuBaseTraits<ZuSemVer> { enum { IsPOD = 1 }; };
  friend Traits ZuTraitsType(ZuSemVer *);
  friend ZuPrintFn ZuPrintType(ZuSemVer *);

private:
  uint64_t m_value = 0;
};

#endif /* ZuSemVer_HH */
