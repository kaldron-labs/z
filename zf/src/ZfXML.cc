//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZfXMLCore.hh>

#include <string.h>

#include <zof/ZuUTF.hh>

#include <zof/ZfXML.hh>

namespace ZfXML {

static constexpr char xmlURI[] = "http://www.w3.org/XML/1998/namespace";
static constexpr char xmlnsURI[] = "http://www.w3.org/2000/xmlns/";

static bool xmlChar(uint32_t c) {
  return c == 0x9 || c == 0xa || c == 0xd ||
    (c >= 0x20 && c <= 0xd7ff) || (c >= 0xe000 && c <= 0xfffd) ||
    (c >= 0x10000 && c <= 0x10ffff);
}

static unsigned utf8Char(const char *p, const char *end, uint32_t &c) {
  auto s = reinterpret_cast<const uint8_t *>(p);
  auto n = ZuUTF8::in(s, uint64_t(end - p), c);
  if (!n || n != ZuUTF8::out(c) || !xmlChar(c)) return 0;
  for (unsigned i = 1; i < n; ++i)
    if ((s[i] & 0xc0) != 0x80) return 0;
  return n;
}

static int digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static bool reference(const char *&p, const char *end, uint32_t &c) {
  if (p == end) return false;
  if (*p == '#') {
    ++p;
    const int base = p != end && *p == 'x' ? (++p, 16) : 10;
    auto begin = p;
    c = 0;
    while (p != end && *p != ';') {
      int d = digit(*p++);
      if (d < 0 || d >= base || c > (0x10ffff - unsigned(d))/base)
	return false;
      c = c*base + d;
    }
    if (p == begin || p == end || !xmlChar(c)) return false;
    ++p;
    return true;
  }
  auto begin = p;
  while (p != end && *p != ';' && p - begin < 4) ++p;
  if (p == end || *p != ';') return false;
  ZuCSpan name{begin, uint64_t(p++ - begin)};
  if (name == "amp") c = '&';
  else if (name == "lt") c = '<';
  else if (name == "gt") c = '>';
  else if (name == "quot") c = '"';
  else if (name == "apos") c = '\'';
  else return false;
  return true;
}

// The destination can be the start of the source or a preceding range in
// the same buffer. Decoding consumes at least as many bytes as it writes.
static ZuSpan<char> decode(ZuCSpan src, char *out, int mode) {
  auto p = src.data();
  auto end = p + src.length();
  auto dst = out;
  while (p != end) {
    auto begin = p;
    // Keep an ordinary run in place or copy it once in the joined-text path.
    while (p != end) {
      auto c = uint8_t(*p);
      if (c < 0x20 || c >= 0x80 ||
	  (mode != Escape::CDATA && c == '&') ||
	  (mode == Escape::Text && c == ']')) break;
      ++p;
    }
    auto n = p - begin;
    if (n && dst != begin) memmove(dst, begin, n);
    dst += n;
    if (p == end) break;

    auto c = uint8_t(*p++);
    if (c == '&') {
      uint32_t u;
      if (!reference(p, end, u)) return {};
      dst += ZuUTF8::out(reinterpret_cast<uint8_t *>(dst),
	uint64_t(p - begin - n), u);
    } else if (c == '\r') {
      if (p != end && *p == '\n') ++p;
      *dst++ = mode == Escape::Attr ? ' ' : '\n';
    } else if (c == '\t' || c == '\n') {
      *dst++ = mode == Escape::Attr ? ' ' : c;
    } else if (c == ']') {
      if (end - p >= 2 && p[0] == ']' && p[1] == '>') return {};
      *dst++ = c;
    } else {
      uint32_t u;
      auto start = p - 1;
      unsigned len = utf8Char(start, end, u);
      if (!len) return {};
      if (dst != start) memmove(dst, start, len);
      dst += len;
      p = start + len;
    }
  }
  return {out, uint64_t(dst - out)};
}

ValueCache::ValueCache() = default;
ValueCache::~ValueCache() = default;

ValueCache &Attribute::typed() const {
  if (!cache) cache = new ValueCache;
  return *cache;
}

ZuSpan<char> Attribute::text(bool terminate) const {
  if (!decoded) {
    value = decode(value, value.data(), Escape::Attr);
    decoded = true;
  }
  if (terminate && value.data()) value.data()[value.length()] = 0;
  return value;
}

Node::~Node() {
  // Clear the subtree without consuming C++ stack for each element.
  Node *pending = nullptr;
  for (auto node = this;;) {
    for (auto &item : node->content)
      if (auto child = ZuMv(item.child).release()) {
	child->next = pending;
	pending = child;
      }
    if (node != this) delete node;
    if (!pending) break;
    node = pending;
    pending = pending->next;
  }
}

const Attribute *Node::attr(Name key) const {
  for (const auto &a : attrs)
    if (a.name == key) return &a;
  return nullptr;
}

ValueCache &Node::typed() const {
  if (!cache) cache = new ValueCache;
  return *cache;
}

ZuSpan<char> Node::text(bool terminate) const {
  if (!decoded) {
    decoded = true;
    if (content.length() == 1 && !content[0].child) {
      auto part = content[0].value;
      direct = decode(part, part.data(), content[0].cdata ? Escape::CDATA : Escape::Text);
    } else {
      char *start = nullptr;
      uint64_t length = 0;
      bool childGap = false, join = false;
      for (const auto &item : content) {
	if (item.child) {
	  if (start) childGap = true;
	} else if (item.value.length()) {
	  auto value = item.value;
	  if (!start) start = value.data();
	  if (childGap) join = true;
	  length += item.value.length();
	}
      }
      if (!start) {
	auto raw = inner;
	direct = {raw.data() + raw.length(), 0};
      } else {
	if (join) {
	  joined.length(length + 1);
	  start = joined.data();
	}
	auto dst = start;
	for (const auto &item : content) {
	  if (item.child || !item.value.length()) continue;
	  auto part = decode(item.value, dst, item.cdata ? Escape::CDATA : Escape::Text);
	  if (!part.data()) return {};
	  dst += part.length();
	}
	direct = {start, uint64_t(dst - start)};
      }
    }
  }
  if (terminate && direct.data()) direct.data()[direct.length()] = 0;
  return direct;
}

static bool nameStart(uint32_t c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' ||
    (c >= 0xc0 && c <= 0xd6) || (c >= 0xd8 && c <= 0xf6) ||
    (c >= 0xf8 && c <= 0x2ff) || (c >= 0x370 && c <= 0x37d) ||
    (c >= 0x37f && c <= 0x1fff) || (c >= 0x200c && c <= 0x200d) ||
    (c >= 0x2070 && c <= 0x218f) || (c >= 0x2c00 && c <= 0x2fef) ||
    (c >= 0x3001 && c <= 0xd7ff) || (c >= 0xf900 && c <= 0xfdcf) ||
    (c >= 0xfdf0 && c <= 0xfffd) || (c >= 0x10000 && c <= 0xeffff);
}

static bool nameChar(uint32_t c) {
  return nameStart(c) || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
    c == 0xb7 || (c >= 0x300 && c <= 0x36f) || (c >= 0x203f && c <= 0x2040);
}

namespace Core {

class Scanner {
  struct Binding {
    ZuCSpan	prefix;
    ZuCSpan	uri;
  };

  struct Frame {
    Node	*node;
    ZuCSpan	qname;
    uint64_t	nsBase;
  };

  char peek() const { return m_p != m_end ? *m_p : 0; }

  bool take(char c) {
    if (m_p == m_end || *m_p != c) return false;
    ++m_p;
    return true;
  }

  bool take(ZuCSpan s) {
    auto n = s.length();
    if (uint64_t(m_end - m_p) < n || memcmp(m_p, s.data(), n)) return false;
    m_p += n;
    return true;
  }

  void space() {
    while (m_p != m_end && whitespace(*m_p)) ++m_p;
  }

  // m_p points to the byte after the opening delimiter.
  char *endAt(ZuCSpan delimiter) {
    while (m_p != m_end) {
      auto found = static_cast<char *>(memchr(m_p, delimiter[0], m_end - m_p));
      if (!found) break;
      m_p = found;
      if (take(delimiter)) return found;
      ++m_p;
    }
    return nullptr;
  }

  bool comment() {
    // The first double hyphen in a comment must introduce its closing delimiter.
    return endAt("--") && take('>');
  }

  bool pi(bool declaration = false) {
    auto begin = m_p;
    auto name = nameParts();
    if (!name.local.length()) return false;
    ZuCSpan target{begin, uint64_t(m_p - begin)};
    if (target.length() == 3 &&
	(target[0] | 0x20) == 'x' && (target[1] | 0x20) == 'm' &&
	(target[2] | 0x20) == 'l')
      if (!declaration || target != "xml") return false;
    if (take("?>")) return true;
    return whitespace(peek()) && endAt("?>");
  }

  bool misc() {
    for (;;) {
      space();
      if (take("<!--")) {
	if (!comment()) return false;
      } else if (take("<?")) {
	if (!pi()) return false;
      } else return true;
    }
  }

  ZuCSpan ncName() {
    auto begin = m_p;
    for (bool first = true; m_p != m_end; first = false) {
      uint32_t c = uint8_t(*m_p);
      unsigned n = 1;
      if (c >= 0x80 && !(n = utf8Char(m_p, m_end, c))) break;
      if (!(first ? nameStart(c) : nameChar(c))) break;
      m_p += n;
    }
    return {begin, uint64_t(m_p - begin)};
  }

  Name nameParts() {
    auto first = ncName();
    if (!first.length() || !take(':')) return {first, {}};
    return {ncName(), first};
  }

  bool resolve(Name &name, bool defaultNS) const {
    auto prefix = name.uri;
    if (!prefix.length() && !defaultNS) return true;
    if (prefix == "xml") {
      name.uri = xmlURI;
      return true;
    }
    if (prefix == "xmlns") return false;
    for (auto i = m_bindings.length(); i;) {
      const auto &binding = m_bindings[--i];
      if (binding.prefix == prefix) {
	name.uri = binding.uri;
	return true;
      }
    }
    return !prefix.length();
  }

  bool bind(Node &node, uint64_t nsBase, ZuCSpan prefix, ZuCSpan uri) {
    for (auto i = nsBase; i < m_bindings.length(); ++i)
      if (m_bindings[i].prefix == prefix) return false;
    // Preserve the original declaration for captured fragments. Allocate only
    // when the URI needs normalization or character reference decoding.
    for (char c : uri) {
      if (c != '&' && c >= 0x20 && uint8_t(c) < 0x80) continue;
      auto copy = new (node.nsStrings.push()) Node::Array<char>;
      copy->length(uri.length());
      uri = decode(uri, copy->data(), Escape::Attr);
      if (!uri.data()) return false;
      break;
    }
    if (prefix == "xmlns" || uri == xmlnsURI ||
	(prefix == "xml") != (uri == xmlURI) || (prefix.length() && !uri.length()))
      return false;
    m_bindings.push(Binding{prefix, uri});
    return true;
  }

  bool start(Node &node) {
    auto begin = m_p;
    node.name = nameParts();
    ZuCSpan qname{begin, uint64_t(m_p - begin)};
    if (!node.name.local.length()) return false;

    auto nsBase = m_bindings.length();
    auto empty = false;
    for (;;) {
      auto before = m_p;
      space();
      if (take('>')) break;
      if (take("/>")) {
	empty = true;
	break;
      }
      if (m_p == before) return false;
      auto name = nameParts();
      if (!name.local.length()) return false;
      space();
      if (!take('=')) return false;
      space();
      auto quote = peek();
      if (quote != '"' && quote != '\'') return false;
      auto value = ++m_p;
      while (m_p != m_end && *m_p != quote && *m_p != '<') ++m_p;
      ZuSpan<char> raw{value, uint64_t(m_p - value)};
      if (!take(quote)) return false;
      if (name.uri == "xmlns" || (!name.uri.length() && name.local == "xmlns")) {
	auto prefix = name.uri.length() ? name.local : ZuCSpan{};
	if (!bind(node, nsBase, prefix, raw)) return false;
      } else {
	node.attrs.push(Attribute{name, raw, {}});
      }
    }

    // Names may depend on declarations that follow their first use.
    if (!resolve(node.name, true)) return false;
    for (auto &attr : node.attrs) {
      if (!resolve(attr.name, false)) return false;
      for (auto prev = node.attrs.begin(); prev != &attr; ++prev)
	if (prev->name == attr.name) return false;
    }
    if (empty) {
      node.inner = {m_p - 2, 0};
      m_bindings.length(nsBase);
    } else {
      node.inner = {m_p, 0};
      m_frames.push(Frame{&node, qname, nsBase});
    }
    return true;
  }

  bool close() {
    auto end = m_p - 2;
    auto begin = m_p;
    auto name = nameParts();
    auto &frame = m_frames[m_frames.length() - 1];
    if (!name.local.length() || frame.qname != ZuCSpan{begin, uint64_t(m_p - begin)})
      return false;
    space();
    if (!take('>')) return false;
    auto &inner = frame.node->inner;
    inner = {inner.data(), uint64_t(end - inner.data())};
    m_bindings.length(frame.nsBase);
    m_frames.length(m_frames.length() - 1);
    return true;
  }

  bool contents() {
    auto &node = *m_frames[m_frames.length() - 1].node;
    if (!take('<')) {
      auto end = static_cast<char *>(memchr(m_p, '<', m_end - m_p));
      if (!end) return false;
      node.content.push(Content{{}, {m_p, uint64_t(end - m_p)}, false});
      m_p = end;
    } else if (take('/')) {
      return close();
    } else if (take("!--")) {
      return comment();
    } else if (take("![CDATA[")) {
      auto begin = m_p;
      auto end = endAt("]]>");
      if (!end) return false;
      node.content.push(Content{{}, {begin, uint64_t(end - begin)}, true});
    } else if (take('?')) {
      return pi();
    } else {
      auto child = node.content.push(Content{ZuPtr<Node>{new Node}, {}, false});
      return start(*child->child);
    }
    return true;
  }

public:
  Scanner(ZuSpan<char> input) : m_p{input.data()}, m_end{m_p + input.length()} { }

  ZuTuple<int64_t, ZuPtr<Node>> run(char *begin) {
    take("\xef\xbb\xbf");
    if (take("<?") && !pi(true)) return {-1, nullptr};
    if (!misc() || !take('<')) return {-1, nullptr};

    ZuPtr<Node> root{new Node};
    if (!start(*root)) return {-1, nullptr};
    while (m_frames.length())
      if (!contents()) return {-1, nullptr};
    if (!misc()) return {-1, nullptr};
    return {m_p - begin, ZuMv(root)};
  }

private:
  // Small documents keep open tags and namespace bindings on the stack.
  // Larger documents spill independently as their active scopes grow.
  enum { ScopeInline = 8 };
  using Bindings = ZtBuiltin<Node::Array<Binding>, ScopeInline>;
  using Frames = ZtBuiltin<Node::Array<Frame>, ScopeInline>;

  char		*m_p;
  char		*m_end;
  Bindings	m_bindings;
  Frames	m_frames;
};

} // Core

ZuTuple<int64_t, ZuPtr<Node>> scan(ZuSpan<char> input) {
  if (!input.length() || input.length() > uint64_t(INT64_MAX)) return {-1, nullptr};
  return Core::Scanner{input}.run(input.data());
}

bool escape(const Emit &emit, ZuCSpan chars, int mode) {
  if (mode == Escape::CDATA) emit("<![CDATA[");
  auto run = chars.data();
  auto p = run;
  if (!chars.length()) {
    if (mode == Escape::CDATA) emit("]]>");
    return true;
  }
  auto end = run + chars.length();
  while (p != end) {
    auto c = uint8_t(*p);
    ZuCSpan replacement;
    if (mode == Escape::CDATA) {
      if (c == '\r') replacement = "]]>&#xD;<![CDATA[";
      else if (c == '>' && p - run >= 2 && p[-1] == ']' && p[-2] == ']')
	replacement = "]]><![CDATA[>";
    } else {
      switch (c) {
	case '&': replacement = "&amp;"; break;
	case '<': replacement = "&lt;"; break;
	case '>':
	  if (p - run >= 2 && p[-1] == ']' && p[-2] == ']') replacement = "&gt;";
	  break;
	case '"':
	  if (mode == Escape::Attr) replacement = "&quot;";
	  break;
	case '\t':
	  if (mode == Escape::Attr) replacement = "&#x9;";
	  break;
	case '\n':
	  if (mode == Escape::Attr) replacement = "&#xA;";
	  break;
	case '\r': replacement = "&#xD;"; break;
      }
    }

    if (replacement.length()) {
      if (p != run) emit(ZuCSpan{run, uint64_t(p - run)});
      emit(replacement);
      run = ++p;
    } else if (c >= 0x80 || c < 0x20) {
      uint32_t u;
      unsigned n = utf8Char(p, end, u);
      if (!n) return false;
      p += n;
    } else ++p;
  }
  if (p != run) emit(ZuCSpan{run, uint64_t(p - run)});
  if (mode == Escape::CDATA) emit("]]>");
  return true;
}

} // ZfXML

namespace ZfXML::Write_ {

using PrefixBuf = ZtString<
  ZtStringBuiltin<32, ZtStringHeapID<"ZfXML.WritePrefix">>>;

void Writer::begin() const {
  if (m_options.declaration) {
    put("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
    if (m_options.indent) put("\n");
  }
}

void Writer::put(ZuCSpan s, int mode) const {
  auto valid = escape(m_emit, s, mode);
  ZmAssert_(valid);
}

void Writer::line(unsigned depth) const {
  if (!m_options.indent) return;
  put("\n");
  constexpr char spaces[] = "                                ";
  uint64_t n = uint64_t(depth) * m_options.indent;
  while (n >= sizeof(spaces) - 1) {
    put(spaces);
    n -= sizeof(spaces) - 1;
  }
  put({spaces, n});
}

Writer::Binding Writer::prefix(Name name, bool attr) {
  if (name.uri == xmlURI) return {name.uri, "xml", 0};
  if (!name.uri.length()) return {};

  for (const auto &preference: m_options.prefixes)
    if (preference.uri == name.uri &&
	(preference.prefix.length() || !attr) &&
	preference.prefix != "xml" && preference.prefix != "xmlns" &&
	availablePrefix(preference))
      return {name.uri, preference.prefix, 0};

  constexpr auto xsiURI = NilURI;
  if (name.uri == xsiURI && availablePrefix({name.uri, "xsi"}))
    return {name.uri, "xsi", 0};

  for (const auto &binding: m_bindings)
    if (binding.uri == name.uri && binding.generated) return binding;

  // Generated and preferred prefixes share the same namespace.
  for (;;) {
    auto id = ++m_nextPrefix;
    PrefixBuf candidate;
    candidate << "ns" << ZuBoxed(id);
    bool reserved = false;
    for (const auto &preference: m_options.prefixes)
      if (preference.prefix == ZuCSpan(candidate)) { reserved = true; break; }
    if (!reserved) return {name.uri, {}, id};
  }
}

void Writer::qualify(const Binding &binding) {
  if (binding.prefix == "xml") return;
  bool declare = binding.uri.length();
  for (auto i = m_bindings.length(); i;) {
    const auto &active = m_bindings[--i];
    if (active.generated == binding.generated && active.prefix == binding.prefix) {
      declare = active.uri != binding.uri;
      break;
    }
  }
  if (!declare) return;

  put(" xmlns");
  if (hasPrefix(binding)) {
    put(":");
    putPrefix(binding);
  }
  put("=\"");
  put(binding.uri, Escape::Attr);
  put("\"");
  m_bindings.push(binding);
}

void Writer::name(const Binding &binding, ZuCSpan local) const {
  if (hasPrefix(binding)) {
    putPrefix(binding);
    put(":");
  }
  put(local);
}

bool Writer::availablePrefix(const Prefix &candidate) const {
  // Default namespaces may be shadowed in descendant elements. An explicit
  // preferred prefix is reserved for its first declared URI.
  if (!candidate.prefix.length()) return true;
  for (const auto &preference: m_options.prefixes)
    if (preference.prefix == candidate.prefix)
      return preference.uri == candidate.uri;
  return true;
}

void Writer::putPrefix(const Binding &binding) const {
  if (!binding.generated) {
    put(binding.prefix);
    return;
  }
  PrefixBuf prefix;
  prefix << "ns" << ZuBoxed(binding.generated);
  put(prefix);
}

Element::Element(Writer &writer, Element *parent, Name name, bool mixed) :
  m_writer{writer}, m_name{name}, m_binding{writer.prefix(name, false)},
  m_bindings{writer.bindings()}, m_mixed{mixed}
{
  if (parent) parent->child();
  m_writer.put("<");
  m_writer.name(m_binding, m_name.local);
  m_writer.qualify(m_binding);
  m_writer.push();
}

Element::~Element() {
  m_writer.pop();
  if (!m_content && m_writer.emptyElement())
    m_writer.put("/>");
  else {
    if (!m_content) m_writer.put(">");
    if (m_children && !m_mixed) m_writer.line(m_writer.depth());
    m_writer.put("</");
    m_writer.name(m_binding, m_name.local);
    m_writer.put(">");
  }
  m_writer.bindings(m_bindings);
}

void Element::text(ZuCSpan s, int mode) {
  if (!s.length() && mode != Escape::CDATA) return;
  content();
  m_writer.put(s, mode);
}

void Element::raw(ZuCSpan s) {
  if (!s.length()) return;
  content();
  m_writer.put(s);
}

void Element::content() {
  if (m_content) return;
  m_writer.put(">");
  m_content = true;
}

void Element::child() {
  content();
  if (!m_mixed) m_writer.line(m_writer.depth());
  m_children = true;
}

} // ZfXML::Write_
