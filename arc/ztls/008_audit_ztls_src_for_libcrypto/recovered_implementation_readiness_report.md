# Implementation readiness review: direct libcrypto use in Ztls

Target: [ztls_direct.md](ztls_direct.md), lines 35–185, with lines 1–34 as
scope context. Reviewed 2026-11-13.

Result: **Not ready for implementation under the EGM implementation-readiness
standard.** The plan records preservation requirements but leaves the final
architecture, failure contracts, and phase boundaries to the implementer.

This is the first review round, not a convergence claim. No plan or source files
were changed. No builds or tests were run. All three reviewers completed in
fresh conversation contexts, without the parent transcript. Host instruction-file
exclusion was not separately tested. Additional reading list: empty; the target
contains no Markdown links to add automatically. Codebase inspection was performed
by the technical reviewers as part of their assigned review.

## Reviewer completion

| Reviewer | Status | Required reads | Findings |
| --- | --- | --- | --- |
| Implementation readiness | Completed | Persona, implementation-readiness standard, target | 2 Blockers, 5 Majors |
| Codebase details | Completed | Persona, implementation-readiness standard, target | 5 Majors |
| Style | Completed | Persona, target; no extra standard assigned | 2 Nits |

The technical reviewers also read relevant repository policies and source files.
The codebase reviewer verified the long-key HMAC claim in the sibling picotls
checkout. No required reviewer input was inaccessible. An initial relative lookup
of picotls failed; the reviewer subsequently read the actual sibling checkout.

## Consolidated actions

Severity labels below retain the reviewers' original judgments. Overlapping
findings are grouped without discarding their individual IDs or severities.

### A1. Complete the exact file-change manifest — Blocker / Major

Sources: readiness-1-1 (Blocker), codebase-1-1 (Major).
Target: lines 41–48, 110–133, 142–171.

The plan currently delegates discovery of consumers and selection of new files
to implementation. It cannot yet define an enforceable list of files to create,
modify, or delete. The uncertainty includes test registrations, public headers,
consumer updates, documentation, and the fate of `ZtlsOpenSSL.cc`.

Before implementation, enumerate exact repository-relative paths and actions.
Perform the consumer inventory during planning. Explicitly exclude the optional
PEM loader and TLS RNG rewrites, or define their complete scope if included.

Evidence: `ztls/src/Makefile.am:8–21` installs the backend header and compiles the
implementation files; `zquic/src/Makefile.am:14–20` registers consumer sources;
`ztls/test/Makefile.am:24–26` does not register a dedicated MD/HMAC/HKDF test.

### A2. Specify final declarations, APIs, ownership, and includes — Blocker / Major

Sources: readiness-1-2 (Blocker), codebase-1-2 (Major).
Target: lines 45–48, 77–85, 110–133.

Phrases such as “if necessary,” “where useful,” and “or another clearly scoped
protocol component” leave the main architectural decisions open. Map every
retained backend symbol group to an explicit declaration file, namespace,
definition file, ownership type, and caller replacement. Provide signatures for
shared HKDF/AEAD operations and the final include graph.

The mapping must include more than the obvious crypto operations:

- `MDAlg`/`MDType`, their aliases, and `ZtEnumImplNS(MDAlg)`.
- `X25519KeySize` and the `ptls_iovec_t` trait specialization.
- Error formatting, which currently combines OpenSSL errors with picotls errors.
- Key ownership and the access required by certificate-signing callbacks.

Evidence: `ztls/src/ZtlsBackend.hh:46–70`, `ZtlsBackend.cc:9–11`,
`ZtlsLib.hh:33–39,51–54`, `ZtlsOpenSSL.cc:593–611`, and the public
`Backend::PKey *` in `ZtlsPK.hh:150–156`.

### A3. Define failure contracts and result translation — Major

Sources: readiness-1-3, codebase-1-3.
Target: lines 54–103.

Step 2.5 tells the implementer to define failure propagation rather than stating
the contract. MD/HMAC operations currently return `void`; HPKE uses boolean
helpers and public `ZuUnion<…, ZeException>` results. Introducing exceptions
without translation boundaries can change observable behavior.

Specify construction/start/update/finish/reset failures, exception type and
diagnostics, output clearing extents, context cleanup, and whether each object
can be reused after a failure. Define where throwing operations become boolean
or union results. Specify copying and movement for both MD and HMAC. Include
focused failure-path verification in addition to successful known-answer tests.

Evidence: `ztls/src/ZtlsMD.hh:31–47`, `ZtlsHMAC.hh:30–51`, and
`ZtlsHPKE.cc:106–165`.

### A4. Choose fetched-algorithm and keyed-context lifetimes — Major

Source: readiness-1-4.
Target: lines 58–61, 82–85, 101–103, 183–185.

“Appropriate lifetimes” does not choose the owner of fetched `EVP_MAC` and
`EVP_KDF` objects, initialization synchronization, concurrent-use rules, or
teardown lifetime. Same-key HMAC reset also needs an explicit strategy, such as
retaining the key or a keyed initial context.

Record these choices and the intended fetch/allocation frequency for each
operation. Retain mutable operation contexts at an explicit ownership boundary.
This gives the performance review a concrete baseline instead of assuming that
direct EVP use is faster.

### A5. Resolve AEAD aliasing, large inputs, and failure clearing — Major

Source: readiness-1-5.
Target: lines 93–103.

“Supported buffer overlap” does not specify exact in-place versus partial
overlap. Handling integer length limits could mean splitting updates or rejecting
input; the plan must choose for both plaintext/ciphertext and AAD.

State the permitted aliasing relationships, large-input behavior, and which
plaintext bytes are cleared on failure. For Age, distinguish the current chunk
from all output provisionally produced by the public operation. Add corresponding
tests. The existing Age `readPayload` guard clears its accumulated `produced`
extent on failure (`ztls/src/ZtlsAge.cc:637–674`); preserve that public behavior.

### A6. Specify synchronized crypto/protocol initialization — Major

Sources: readiness-1-6, codebase-1-4.
Target: lines 128–130.

Choose named initialization functions, signatures, one-time ownership, failure
behavior, and exact TLS/QUIC call-site replacements. State which entry points
install hooks and which initialize only standalone cryptography.

This is a concurrency requirement, not only a declaration move. Existing
`Backend::init()` serializes hook installation through a function-local static.
`Pico::install()` itself uses an unsynchronized mutable `static bool` and writes
process-global callback pointers. Calling it directly from multiple new entry
points could lose the existing synchronization.

Evidence: `ztls/src/ZtlsOpenSSL.cc:444–450`, `ZtlsPico.cc:167–173`,
`ZtlsLib.cc:19–21`, `ZtlsRandom.hh:23–28`, `Ztls.hh:1964–1973`, and
`zquic/src/ZquicCrypto.cc:1000–1008`. Verify standalone crypto leaves protocol
hooks uninstalled and concurrent protocol initialization installs them safely.

### A7. Define buildable phase boundaries — Major

Source: readiness-1-7.
Target: lines 35–150, 166–178.

Numbered sections do not identify the changes that must land atomically to leave
each phase buildable and testable. Build registrations appear after source
relocation/removal, and validation largely appears at the end.

For each phase, pair source/API changes with consumer includes, build inputs,
and focused tests. Add a build/test gate before proceeding, especially before
deleting backend files or changing initialization. Separate inventory/design
completion from executable migration phases.

### A8. Resolve the existing TOTP discrepancy before prescribing vectors — Major

Source: codebase-1-5.
Target: lines 158–159, with preservation constraint at lines 30–32.

The plan requires both preserved public cryptographic results and TOTP known
answers. Current TOTP truncation copies four digest bytes into a native-endian
integer rather than decoding the standard's big-endian integer. Standard vectors
will therefore expose a pre-existing discrepancy on supported little-endian
targets even if the HMAC migration preserves every digest byte.

Choose explicitly whether this migration preserves current TOTP results or also
corrects truncation. If correcting it, add that behavioral change and its files
to scope. Otherwise use migration-equivalence coverage and track the independent
defect separately. Specify deterministic time control for tests: `calc()` reads
the current clock and currently exposes no time parameter.

Evidence: `ztls/src/ZtlsTOTP.cc:15–29`, `ZtlsTOTP.hh`, and
`zu/src/ZuLib.hh:789–804`. No TOTP test was found in `ztls/test` or `ztls/itest`.
This discrepancy is a source-inspection finding; no vector test was executed.

### A9. Make the picotls inspection claim traceable — Nit

Source: style-1-1.
Target: lines 62–64. Editorial action: CALIBRATE.

“The inspected local picotls implementation” does not identify a file, function,
or revision. Cite the source and inspected revision, or retain only the required
long-key HMAC behavior. The codebase reviewer verified the present local claim
in `/home/ubuntu/src/zpicotls/lib/picotls.c:7249–7266`; the claim was not found false.

### A10. Replace colloquial failure wording — Nit

Source: style-1-2.
Target: lines 70–73.

Replace “avoid returning usable-looking output after failure” with a concrete
contract, for example: “Do not return cryptographic output as successful after
an allocation or EVP failure.” The substantive failure rules still need A3.

## Traceability

| Original finding | Reviewer severity | Consolidated action |
| --- | --- | --- |
| readiness-1-1 | Blocker | A1 |
| readiness-1-2 | Blocker | A2 |
| readiness-1-3 | Major | A3 |
| readiness-1-4 | Major | A4 |
| readiness-1-5 | Major | A5 |
| readiness-1-6 | Major | A6 |
| readiness-1-7 | Major | A7 |
| codebase-1-1 | Major | A1 |
| codebase-1-2 | Major | A2 |
| codebase-1-3 | Major | A3 |
| codebase-1-4 | Major | A6 |
| codebase-1-5 | Major | A8 |
| style-1-1 | Nit | A9 |
| style-1-2 | Nit | A10 |

## Next decision

The review has completed its initial audit. Findings remain open; no remediation
has been approved or applied. Resolve the findings through the EGM resolver,
update the plan manually, or conclude the review with the limitations recorded.
