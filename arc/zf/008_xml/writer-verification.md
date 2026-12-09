# XML writer verification

The public writer emitted the document below with two-space indentation
enabled. The text belongs to a mixed-content element, so the writer inserts
no formatting whitespace inside it.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<message attr="a&#x9;b">a&#xD;b<cdata><![CDATA[a]]]]><![CDATA[>b]]>&#xD;<![CDATA[c]]></cdata></message>
```

The check compiled this emitter against the configured Clang debug build.

```cpp
#include <iostream>

#include <zof/ZfXML.hh>

struct Message {
  ZuCSpan attr = "a\tb";
  ZuCSpan text = "a\rb";
  ZuCSpan cdata = "a]]>b\rc";
  friend ZfXML::AsTag<"message"> ZfXML_Fmt(Message *);
};

ZfStruct(, (Message, XML),
  (attr, (XML::Attr<"attr">), String),
  (text, (XML::Text), String),
  (cdata, (XML::CDATA), String));

int main() {
  ZfXML::WriterOptions options;
  options.indent = 2;
  options.declaration = true;
  ZfXML::save(std::cout, Message{}, options);
}
```

Both independent parsers passed on the emitter's output. `xmllint --noout`
checked document syntax. Python's ElementTree also checked the decoded values
and the absence of added character data.

```python
import sys
import xml.etree.ElementTree as ET

root = ET.parse(sys.argv[1]).getroot()
assert root.tag == 'message'
assert root.attrib == {'attr': 'a\tb'}
assert root.text == 'a\rb'
assert len(root) == 1
assert root[0].tag == 'cdata'
assert root[0].text == 'a]]>b\rc'
assert root[0].tail is None
```

The writer precomputes retained-field states before emitting wrappers or
attributes. Standalone array entries and map values resolve their own
properties, and nested handlers retain the outer operation's facet and
filter. Attribute declarations are emitted in a separate pass from their
values. Scalar lists stream tokens with one separator between items. A
CDATA list uses a bounded-inline string with heap fallback to emit one
character value. Fragments stream verbatim and use no escaping buffer.

The change-scoped source verifier reported no findings in the writer
sources. Its two dependency reviews were existing private-member references
in [ZmAtomic.hh](../../../zm/src/ZmAtomic.hh).
