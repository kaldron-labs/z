# Remaining Zu verifier findings

`scripts/zverify --module zu --jobs 6 --json` covered 138 files without
analysis errors or coverage gaps. It reported 61 findings marked proven
and four callback findings marked for review.

| Check | Count |
| --- | ---: |
| Line width | 38 |
| Public fields below member functions | 15 |
| Repeated pure reads | 5 |
| Named or scoped enums | 3 |
| Callback borrow marked for review | 4 |

The callback findings concern synchronous calls in
[`ZuSearch.hh`](../../../zu/src/ZuSearch.hh) and
[`ZuUnion.hh`](../../../zu/src/ZuUnion.hh), including dispatch through
[`ZuSwitch.hh`](../../../zu/src/ZuSwitch.hh).

The scan reported zero identifier-length or returned-local-borrow findings.
[`ZuPP.hh`](../../../zu/src/ZuPP.hh) scopes the identifier-length
suppression to the macro name formed by token pasting.
