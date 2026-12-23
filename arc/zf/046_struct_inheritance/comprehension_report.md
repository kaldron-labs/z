## What this proposes

`ZfDerive` combines reflected base fields in caller-specified order, appends local fields and rejects duplicate IDs at compile time. Adapted accessors convert a derived object to the correct base before reading or writing. Public field lookup searches completed field lists so inherited and rendered fields can be named directly.

## How the existing system works, per this document

A derived type can inherit one reflected base’s field list through overload lookup. Declaring `ZfStruct` on the derived type hides that list. Runtime accessors that interpret a complete object’s address as a secondary base’s address can read or overwrite the wrong member.

- **Major — Non-Goals and Lookup by field ID.** The promise to leave lookup unchanged for existing declarations conflicts with replacing `ZfField` expansion for ordinary structs and custom renders. Clarify whether the promise concerns overload resolution, source compatibility, or both.
- **Major — Declaration and field order.** The draft distinguishes registered empty bases from unknown types but leaves unclear whether an intermediate type that inherits reflection solely through overload lookup qualifies as a reflected base. Give an example of that case and its expected outcome.
- **Nit — Declaration and field order.** The diagram introduces `Core`, facets, active fields and matchers before explaining their roles. A short definition of each at first use would help readers understand why lookup and runtime access use different lists.
