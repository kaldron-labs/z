# Final architecture check

- **F1 Blocker — Registration and facets.** Require safe field and matcher
  behavior with missing facets and precedence for explicit derived renders.
  Leave the exact overload mechanism open.
- **F2 Major — Declaration and field order.** Combine registration questions
  into one eligibility rule. Evaluate ZuStructured for ownership and the
  Core matcher declaration for identifying Zf registrations, including empty
  lists, before adding metadata.
- **F3 Major — Lookup by field ID.** Clarify compatibility. A separate
  inherited lookup API would require separate rules for indices and renders.
  Reuse strict lookup and compare existing uniqueness support.
- **F4 Nit — Cost and verification boundaries.** The Problem already
  explains data corruption. Keep rationale brief, with measurements and
  acceptance criteria in verification.
