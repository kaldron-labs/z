# Sharing compile-time schema validation across adapters

Zfb's record wire-slot layout is retained. The part that Zfb, Zpb and FIX can share is a validation result keyed by the metadata that determines it. A common numeric wire slot across protocols would change the meaning of projections.

| Adapter | Validation key and scope |
| --- | --- |
| Zfb | The ordered exported names of the complete schema, including synthetic union discriminator names. Native rows and projected accessors reuse the collision check when those names agree. Renaming a field can introduce a collision and produces a separate check. [Zfb.hh](../../../zfb/src/Zfb.hh) |
| Zpb | The complete structured field list supplies ordinary numbers, including skipped fields. A message's tag sequence includes each oneof alternative. Numeric range checks are keyed by tag and duplicate checks by tag sequence. Reflection and field access share the source-name lookup used for projections. [Zpb.hh](../../../zpb/src/Zpb.hh) · [ZpbReflect.hh](../../../zpb/src/ZpbReflect.hh) |
| FIX | Field-property validity is shared by type code and relevant FIX properties. A component's leaves contribute primary and binary payload tags to the parent scope. A repeating group starts its own scope. The inspector can merge identical readers across message types and must reject conflicting payload tags for the same primary tag. [ZfixFmt.hh](../../../zfix/src/ZfixFmt.hh) |

Two details matter for compatibility. Zpb uses `ZuStructured<O>` to determine complete declaration order. In the probe, an implicitly numbered field after a skipped declaration had tag 3 on the native row and tag 2 on its tuple, which omits skipped fields. Both the baseline and the new implementation produced these numbers. The implementation also enforces Zpb's documented all-explicit or all-implicit rule for ordinary fields and diagnoses reserved and duplicate standalone oneof numbers. [Tuple field definitions](../../../zu/src/ZuStruct.hh) · [Zpb numbering contract](../../../zpb/README.md)

The shared name index retains the first occurrence and separately records ambiguity. A facet can select the first matching field, whereas a codec lookup can require a unique match. The numeric uniqueness check allocates compile-time scratch in proportion to the number of tags, including for sparse Protobuf and FIX schemas. [ZuStruct.hh](../../../zu/src/ZuStruct.hh) · [ZuSeq.hh](../../../zu/src/ZuSeq.hh)

## Single-file Clang Debug comparison

The measurement replays the local Clang Debug consumer flags directly on [ZpbReflectTest.cc](../../../zpb/test/ZpbReflectTest.cc). Each entry is the mean of two uninstrumented runs. The full compile includes debug information.

| Compile | Baseline peak RSS | Final peak RSS | Reduction | Baseline time | Final time |
| --- | ---: | ---: | ---: | ---: | ---: |
| Syntax only | 507.1 MiB | 486.4 MiB | 4.1% | 5.86 s | 5.44 s |
| Full object | 596.9 MiB | 575.6 MiB | 3.6% | 7.71 s | 7.08 s |

The reflection executable exercised all 24 test groups. A separate verification run of the same translation unit included focused Zfb and FIX fixtures. It exercised Zfb serialization, verification and view access, FIX tag inspection, and compile-time acceptance and rejection of schema variants. The timing runs used the original translation unit without those added fixtures. FIX's memory impact has not been measured independently.

## Other adapters

JSON maps input object keys to selected fields. CSV maps a file's header to field indices. Both already share their name matcher by field list, and input order determines the runtime positions. The tree loader follows the same model. CBOR's canonical map-key order depends on the selected encoded keys, ASN.1 derives ordering from the facet's active fields and format annotations, and D-Bus uses the selected signature order. These adapters could share computation for identical effective field lists, but the code examined supplies no equivalent reason to introduce fixed native-record slots. gRPC framing delegates Protobuf encoding and verification to Zpb and picks up its change directly. [JSON](../../../zf/src/ZfJSON.hh) · [CSV](../../../zf/src/ZfCSV.hh) · [Tree loader](../../../zf/src/ZfTreeLoad.hh) · [CBOR](../../../zf/src/ZfCBOR.hh) · [ASN.1](../../../zf/src/ZfASN1.hh) · [D-Bus](../../../zf/src/ZfDBUS.hh) · [gRPC](../../../zgrpc/src/ZgrpcFrame.hh)
