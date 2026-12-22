## `zmq_pgm` integration

### 1 support both `OPT_FRAGMENT` and no `OPT_FRAGMENT`

- `zmq_pgm`-specific protocol configuration parameter `bool fragment`, defaults to `true`
  - `Zmq::HubCf` should contain a `const ZfCf::AnyNode *protocolCf = nullptr`
  - this is passed through to the protocol back-end
  - see `Zdb.hh` for the pattern to follow
- if `fragment` is false, tx stream errors if max payload size (MPS) exceeded
- `Protocol` back-end interface needs to provide `virtual unsigned mps() { return 0; }`,
  which is an optional limit on the tx stream individual buffer payload size, 0 means no limit

### 2 integrate into Z build system, compile with same C++ compiler and options

- copy openpgm source code into `zmq_pgm/src`
  - preserve licensing
- minimally port to C++ to enable compilation with C++ compilers
- create interoperability test suite in `zmq_pgm/itest`
  - interopability testing depends on the canonical openpgm
  - change `zconfig` so openpgm becomes an interop-only dependency of `zmq_pgm`
  - interoperability tooling (as opposed to testing) goes in `zmq_pgm/interop`

### 3 migrate C to C++:

convert all C patterns to natural C++, for example:
- `typedef struct X { ... } Y;` -> `struct Y { ... };`
- adopt member functions `R Y_foo(Y *, ...)` -> `struct Y { R foo(...); };`
  - adopt `const`

### 4 rename files to `ZmqPGM...` (camel case, aligned with Z)

rename all types, functions, macros etc. to conform to Z guidelines for casing, etc.
- use namespaces where appropriate
- example: `struct foo_bar { void baz(); }` -> `struct FooBar { void baz(); }`

### 5 adopt `zu`

delete and replace C code that duplicates `zu` facilities

### 6 adopt `zm`

delete and replace C code that duplicates `zm` facilities

in particular:
- containers (hash tables, intrusive linked lists, etc.)
- heap identifiers
- `ZmLocal` / `ZmScratch`

### 7 adopt `zt`

delete and replace C code that duplicates `zt` facilities

in particular:
- enums (`ZtEnumNS`)
- arrays, strings
- ensure heap-identification

### 8 adopt `ze`/`zf`/`zi`

delete and replace C code that duplicates `ze`/`zf`/`zi` facilities

in particular:
- `ZiIOBuf`
- `ZiMultiplex`
- `ZiRx`/`ZiTx`/etc.
- `ZfStruct`

### 9 delete app-facing API, fold into `zmq_pgm`
