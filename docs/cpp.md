# C++ language and portability

Part of the repository guidance mapped in [AGENTS.md](../AGENTS.md).

## Use of C++ language
### Core language
- Compile as GNU C++2b
- DO NOT USE:
  - C++ concepts or `requires`
  - anonymous namespaces in `.cc` files (use file-scope `static`)
  - non-specific capture packs `[&]` or `[=]`
    - Preserve each capture mode when naming captures. For a lambda using only
      `span` by reference, change `[&]` to `[&span]`. A borrowed view can
      still refer to the original storage when the view itself is copied.
  - `enum class`, `enum T`, or `enum : T`
  - constant macros like `UINT64_C(x)` (use `uint64_t(x)` instead)
- Use advanced C++ where it is expressive and efficient
  - Where C and C++ offer the same facility, prefer the C form:
    - Example: `#include <string.h>`, not `<cstring>`.
    - Where C99 conflicts with C++, use the GNU C++2b form.
- Do not define pure forwarding functions to bases that do not add any logic, use `using` declarations to hoist the base definition into the derived class
- Use `ZuLib.hh` functions in preference to STL, in particular:
  `ZuAssert`, `ZuMv`, `ZuFwd`, `ZuDecay`, `ZuDeref`, `ZuStrip`, `ZuIfT`, `ZuIsConvertible`, `ZuIsConstructible`, `ZuLaunder`, `ZuPun`, `ZuCanOverlap`
- Reserve `ZuAddr` for constant evaluation. Use `&` for ordinary runtime
  address-taking and capture a borrowed callable directly by reference.

Invoke a callable reused in a loop as an lvalue. Forwarding it on every
iteration can select a consuming rvalue overload on the first invocation.

### Base class order

Declare base classes in this order:

1. `ZmHeap`, when present.
2. The intrusive reference-counted base: `ZmObject`, `ZmPolymorph`,
   `ZuObject`, `ZuPolymorph`, or another base providing the reference count
   used by `ZmRef` or `ZuRef`.
3. Other bases.

The reference-counted base comes first when there is no `ZmHeap`, and
immediately after `ZmHeap` otherwise. Apply the same order through aliases
and bases that inherit these facilities. A base providing both heap allocation
and reference counting occupies the first position.

```cpp
class Item : public ZmHeap<Item>, public ZmObject, public Payload {
friend inline ZuStringT<"Item"> ZmHeapID(Item *);
};
```

This specifies declaration order; virtual inheritance and primary polymorphic
base selection can affect physical layout. When repairing an existing list,
check base constructor and destructor dependencies and constructor initializer
order, and rebuild affected consumers because object layout can change.

### Function pointer aliases

Use `using` for function pointer aliases in C++ code. Keep the existing
calling convention and language linkage when converting an alias.

```cpp
using Callback = void (*)(int);
```

In C source and headers shared with C callers, use `typedef`.

### Primitive integer types
- use `int` and plain unadorned `unsigned` as the primary local variable integers
  - the following are static asserted in the foundational Z header `ZuLib.hh`:
    - `sizeof(int) == sizeof(unsigned)`
    - `sizeof(int) >= sizeof(int32_t)`
    - `sizeof(unsigned) >= sizeof(uint32_t)`
- the principle is that `int` and `unsigned` will naturally match the CPU's registers
- where 64bits is required, use `int64_t` and `uint64_t`
- for types that might be stored in high volumes, i.e. where memory pressure may be significant, use the smallest type that spans the required range of values:
  - enums are often `int8_t` (they must be signed)
- do NOT unnecessarily assert, for example checking that a `uint32_t` is `<= UINT_MAX`

When widening a field for an ABI, identify its valid value range, arithmetic
invariants, disk layout, and wire encoding separately. For `ZuTime`, the
kernel layout requires 64-bit nanosecond storage. Normalized fractions range
from 0 through 999,999,999. Exercise carry, borrow and overflow with valid
operands. Change a persistent or wire format only under its own contract.

### Static polymorphism and constraints
- Prefer CRTP, templates, and compile-time dispatch over virtual polymorphism.
- Use templates and CRTP to factor common code; keep logic DRY without adding weak abstractions.
- Prefer deduced `auto` return types for functions that merely return a cast, especially CRTP accessors: `auto impl() { return static_cast<Impl *>(this); }` rather than spelling `Impl *`.
- Express constraints with SFINAE and detector traits.
  - Keep function return types free of SFINAE expressions. See [SFINAE parameter constraints](#sfinae-parameter-constraints) for the template parameter form.
  - Consolidate overloads that would otherwise become redeclarations with `if constexpr`, preserving their combined participation constraint and result types.
  - Generic hidden friends from different class specializations need a class-specific template discriminator; defaulted type constraints alone do not distinguish their declarations.
  - Prefer `typename = void` plus `decltype(CODE, void())` specializations to test whether `CODE` is well-formed.
  - Do not replace established `ZuIfT`/detector idioms with concepts.
  - Prefer SFINAE in function template parameters to return types, because templated return types bloat the symbol table and debug information
- For optional CRTP callbacks, prefer side-effect-safe base defaults and direct calls such as `impl()->callback(...)`.
  - Defaults should be harmless: `return true`, `return nullptr`, or no-op.
  - Use `if constexpr` traits only when a safe base default cannot express the behavior.
- Control inherited CRTP interfaces with access-changing `using` declarations.
  - Hide a base function with `private: using Base::X;` when the derived class encapsulates it and dependent callers must not access it directly, or when the derived class intentionally replaces it in the public interface with a new function of the same name.
  - Hoist a base function into the public interface with `public: using Base::X;`.

#### SFINAE parameter constraints

When a parameter exists only to constrain a function template, put the
constraint in the type of an unnamed template parameter with a default value.
Use `ZuIfT<condition, int> = 0` or the equivalent wrapper with an `int`
result. This keeps the constraint in force when a caller supplies the
argument explicitly.

```cpp
template <typename L, ZuStatelessLambda<L, ZuArgList<L>, int> = 0>
void visit(L);
```

If a `decltype(X, int()) = 0` parameter already wraps an equivalent
`ZuIfT<condition, int>` expression, use the alias directly. When `X` is a
Boolean condition, `decltype` tests whether the expression is well-formed
and accepts a false result. Use `ZuIfT<condition, int> = 0` when the
condition must be true. Keep expression detection where participation
depends on whether a call, construction, or member access is well-formed.
Keep type-valued defaults when the template consumes the selected type or a
partial specialization uses the parameter for detection. Review overload
identity and explicit template arguments before changing existing signatures.

### ADL tagging
- Use friend functions and ADL to tag types and expose compile-time metadata.
  - Example: `friend ZuStructPrint ZuPrintType(DB *)`; `decltype(ZuPrintType(...))` lets `ZuPrint` choose formatting.
  - Example: `ZuFields_(O *, Facet *)` lets `ZuStruct` discover fields.

### Style
- Write idiomatic, natural, maximally expressive code for veteran C++ engineers.
- Prefer brevity, expert idioms, and precise structure over readability for novices.
- Do not disdain "Hacker's Delight" style when it is clear, correct, and faster.
- Use shifts for integer multiplication and division by power-of-two literals:
  `x<<3` instead of `x*8`, and `x>>3` instead of `x/8`. For signed division,
  shift only when the value is nonnegative, since rounding otherwise differs.
- Do not put spaces on either side of `/` in division expressions: write `x/y`.
- `auto ptr = ...` not `auto *ptr = ...`
- Strongly prefer `T(u)` to `static_cast<T>(u)` in all cases where they're equivalent

### Portability and compiler features
- Use `alignas(T)` for alignment declarations and `alignof(T)` for alignment
  queries. Zverify prohibits the GNU spellings `__aligned__` and `__alignof__`.
- Target gcc and clang; use `__GNUC__`, intrinsics, `int128_t`, and `uint128_t` where appropriate.
- Target Linux and native Windows with MinGW-w64. Use `_WIN32` for Windows-specific paths.

### Caller source location

Capture the caller's source location with a macro that expands `__FILE__`
and `__LINE__` at the call site. Do not use `__builtin_FILE` or
`__builtin_LINE`, including in default arguments. For diagnostics, use
[`ZiLOG` or `ZeEVENT`](framework.md#errors-and-events), which already capture
this metadata.

### Enums
- do not use `enum class`, `enum T`, or `enum : T`
  - Z **intentionally** uses enums as fully convertible with integers
    - enum values should be directly usable as compile-time array indexes, etc.
    - if a type is integral and size <= `sizeof(int)`, enum values are used in preference to `static constexpr` constants
  - if the enum needs to be type-aliased by dependents, use `struct E { enum { ... } };`
  - otherwise use `namespace E { enum { ... } };` because this permits dependents to `using namespace E`
  - above `zm` use `ZtEnum`:
    - if an external API type
    - if callers need name lookup at run-time

### Constant literals
- Do not use raw string literals, including custom delimiters and encoding
  prefixes. Use regular string literals with escapes such as `\"`, `\\` and
  `\n`. Split long strings across adjacent literals.
- Pass plain string literals to `ZuString` non-type template parameters,
  including their defaults. Use `"text"_z` when an `auto` parameter such as
  `Deflt` needs a structural string value.
- when a constant literal is integral or boolean and does not need to be wider than `int`, use `enum { X = 42 };` in favor of `static constexpr T = 42`
- When an operation needs a structural compile-time string, declare it as
  `constexpr auto name = "text"_z`. For a named literal consumed at run time,
  use `constexpr char name[] = "text"`. Reserve `ZuSpan` and `ZuCSpan` for
  non-owning run-time views. For a heterogeneous collection of literals, use
  a `constexpr` array of C-string pointers and construct a span only at the
  use boundary.

## Use of STL and other dependencies
- minimize use of STL, BUT
- use `iostream`, `std::cout`, `std::cerr`, `std::flush`, etc.
  - `ZuTestUtil` dependents use `log` for test diagnostics
  - do NOT use `std::cerr` for logging errors when `ZiLog` is available
  - do NOT use `Zi::stdErr()` or `Zi::stdOut()` in preference to `std::cout` or `std::cerr`
    - `Zi::std...` are only to be used for redirection when a `ZiFile` type is required
- use `Zu` alternatives to STL: example: `ZuIfT` instead of `enable_if`
- maximally leverage the Z framework foundation libraries:
  - `zu`, `zm`, `zt`, `zf`, `ze`, `zi`

### Exceptions and Error Returns
- never throw exceptions on a hot path during systained program run
- above `ze`, do not throw anything other than `ZeException`-derived types in Z
- prefer returning `ZuUnion<T, ZeException>` (`T` is most often `void`) to throwing exceptions
  - `T` is the normal return, `ZeException` is the type-erased `ZeEvent` for the error
  - EXCEPT prefer exceptions to `ZuUnion<T, ZeException>` return values:
    - during one-time initialization or configuration occurring exclusively during program startup
- see also [Errors and events](framework.md#errors-and-events).

## Windows
- MSVC/Intel compatibility is a non-goal
- Targets are gcc and clang under MinGW / MSYS2, 64bit only
- do not use the `*W()` variant names, the build is always `wchar_t`-enabled:
  - use `GetTempPath`, not `GetTempPathW`
