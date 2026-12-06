# C++ member access in zverify

`friend_member_access` recognizes the enclosing class when Clang indexes a lambda through its closure call operator. Class ownership also follows the declaring context of an out-of-line nested definition. A lambda in an unrelated friend class still reports direct access to another class's private members. [Implementation](../../../tools/zverify/cpp.mjs) · [Regression fixtures](../../../tools/zverify/test/cpp.test.mjs)

The correction covers IOCP's send-completion lambda and the out-of-line nested TOML parser. [ZiMxIOCP](../../../zi/src/ZiMxIOCP.cc) · [ZfTOML](../../../zf/src/ZfTOML.cc)

Callback argument lookup stops at a containing lambda. A local helper in the resolver's TXT callback stays local, while a closure passed to a retaining function inside another lambda still reports. [ZiResolver](../../../zi/src/ZiResolver.cc) · [Regression fixture](../../../tools/zverify/test/cpp.test.mjs)
