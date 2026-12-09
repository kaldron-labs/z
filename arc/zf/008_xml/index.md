# XML adapter

The XML adapter uses `ZfStruct` mappings for attributes, element text, nested
structures, ordered collections, and typed embedded JSON. The scanner owns the
structure and keeps lexical views over writable input. The writer emits XML
directly to the selected sink.

- [XML specification](spec.md)
- [Implementation plan](plan.md)
- [Adapter conventions](../../../docs/adapter_patterns.md)
- [Public API and lifetime example](../../../zf/README.md#xml)
- [Scanner allocation and selection measurements](scanner_notes.md)
- [Independent writer verification](writer-verification.md)
- [Integration verification](verification.md)
- [Original synthetic schema fixture](../../../zv/test/schema-fixture.xml)
- [In-memory XML tests](../../../zf/test/ZfXMLTest.cc)
- [File-backed schema test](../../../zv/test/ZvXMLTest.cc)
- [Initial zoom-out review](zoom_out_report.md)
