# Same-type member access

The [checker](../../../tools/zverify/syntax-rules) recognizes the injected
class name in inline and out-of-line members of a template specialization.
The [regression fixture](../../../tools/zverify/test/cpp-test) covers copy
construction, assignment, pointer access and access from a friend class.
The installed verifier no longer flags [ZmAtomic](../../../zm/src/ZmAtomic.hh#L391)
at lines 391 and 399.

## Singleton accessors

The singleton rule previously treated the injected name in
[ZfSchemaT::instance](../../../zf/src/ZfStruct.hh#L3726) as a concrete type.
It now recognizes the current specialization in the owning accessor under
the [template-dependent exception](../../../docs/framework.md#storage-and-lifetime).
The header fixture checks that concrete specializations, member templates
of concrete owners and foreign lookups still produce findings.

Lint passed. Vitest reported 130 passes and one skip. The installed verifier
reported only the existing 77 member alignment findings in the ZfTree scan.
