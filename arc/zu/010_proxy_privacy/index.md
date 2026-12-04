# Bitmap and array proxy privacy

[`ZuBitmap_::Bit`](../../../zu/src/ZuBitmap.hh) and the element proxies
in [`ZuMArray`](../../../zu/src/ZuMArray.hh) and
[`ZuVArray`](../../../zu/src/ZuVArray.hh) use `m_` for their private
reference and index members. `ZuMArray_::Array` no longer grants friendship
to its element proxy. `ZuVArray_::Elem` uses private `Array::get` and
`Array::set` methods so the array invokes its own callbacks.

All 42 Zu unit tests passed, and the downstream Zf library rebuilt.
[`ZuMArrayIterTest`](../../../zu/test/ZuMArrayIterTest.cc) now verifies
writes through a mutable `ZuVArray`. The focused bitmap and array tests
passed with AddressSanitizer, LeakSanitizer, and Valgrind. GCC accepted the
bitmap and array tests. `zverify` reported no proxy privacy findings and
still reported the existing field-order finding in `ZuBitmap.hh`.
