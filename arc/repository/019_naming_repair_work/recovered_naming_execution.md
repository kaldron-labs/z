# Naming repair execution

Execution of [naming_repair.md](naming_repair.md), started 2026-11-09.
The pre-existing documentation/review edits are preserved.

## Build coordination

Reuse existing Clang debug configuration (`clang++`, `-g -DZDEBUG`).
All build/test invocations share the eight-slot FIFO make jobserver through
`python3 /tmp/naming-repair/make.py -C <directory> [target]`.
Phase completion and freezes require actual successful builds/tests.

## Zdf mapping decisions

| Owner | Original | Disposition and contract evidence |
| --- | --- | --- |
| `Zdf.hh` namespace alias | `FieldDecoderFlags_` | Applied `FieldDecoderFlags`. Computes the bit flags consumed by `FieldDecoder_`; no wrapping alias/API or destination declaration exists. `FieldDecoder` is a different alias and retains its implementation relationship. |
| `Store` | `open_recoverNextSeriesID_Fixed`, `open_recoverNextSeriesID_Float` | Applied `open_0`, `open_1`. `open()` invokes fixed recovery; its existing else branch invokes float recovery. Existing callbacks, branches, and `opened(bool)` are preserved exactly. No destination declarations exist. |

## Zpb mapping decisions

| Owner | Original | Disposition and contract evidence |
| --- | --- | --- |
| `Zpb.hh` namespace growth policy | `ioGrow_` | Applied `ioGrow`. Standalone `ZiIOBuf::realloc` policy returns requested size; no wrapper or destination declaration. Same-spelled Zfb policy belongs to an excluded owner and is preserved. |
| Handler implementation in `Zpb.hh` | `ctorState_` | Applied `ctorState`. Collects field state for `ctor`, `alloc`, and placement `new_`; these construct objects after state collection, rather than wrapping this function. No destination declaration exists. |
| `zprotoc.cc` `Symbol` and `generatedNames` lambda | `helper` | Applied `symbolKind` to classification field/argument and bound uses, and `mapSymbol`, `arraySymbol`, `unionSymbol` to the three branch locals. No destination declarations in their scopes; all generated-name strings and diagnostics preserved. `namespace_` remains a reserved-word escape. |
| itest support header | `ZpbTestUtil.hh`, `ZpbTestUtil_HH` | Applied `zpbtestutil.hh`, `zpbtestutil_HH`, updating both includes, distribution header input, and README reference. Component namespace `ZpbTest` preserved. |

Zdf and Zpb verification remains pending their prescribed phases (13 and 9).
