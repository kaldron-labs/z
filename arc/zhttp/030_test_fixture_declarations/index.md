# Test fixture declarations

Extended the existing declaration repairs across the [HTTP unit tests](../../../zhttp/test).
Owned test strings use concrete `ZuDerive` types with named heaps. The idle
server tests reuse the certificate paths already stored by their fixture.
Verbose member types use local aliases, and affected fixture layouts group
related state while putting larger members before smaller members.

Checked member sizes with Clang on Linux x86-64 and checked the patch with
`git diff --check`. The isolated Clang Debug build was stopped on request
before the unit suite ran.
