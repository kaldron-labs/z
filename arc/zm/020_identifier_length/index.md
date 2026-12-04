# Identifier length findings

The two allocator trait aliases and four ring macros keep their names with
line-local `identifier_length` suppressions. The three test functions use
shorter names in their declarations, test scopes, and registrations.

The focused verifier scan reported zero identifier-length findings. All four
affected unit tests passed in debug, under AddressSanitizer, and under
Memcheck.
