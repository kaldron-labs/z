Use `arc/zf/046_struct_inheritance` for this work.

with:
```cpp
struct A { int foo; };
struct B : public A { int bar; };
ZfStruct(, A, (foo,, Int32));
```
there is currently no way to:
```
ZfStruct(, B, (bar,, Int32));
```
and have B's fields include A's.

A possible macro could be:

```
ZfDerive(, B, A, (bar,, Int32)); // A is an extra argument
```

... which would specify that B's field typelist should be prepended with A's.

to handle MI:

```
struct A { int foo; };
struct B { int bar; };
ZfStruct(, A, (foo,, Int32));
ZfStruct(, B, (bar,, Int32));
struct C : public A, public B { int bah; };
ZfDerive(, C, (A, B), (bah,, Int32)); // (A, B) is an extra argument
```

... which would specify that C's field typelist should be prepended with A's then B's.
