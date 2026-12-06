# Enforce Zt template constraints

Replaced 63 constraint-only type defaults with defaulted integer template
parameters in [ZtArray](../../../zt/src/ZtArray.hh),
[ZtString](../../../zt/src/ZtString.hh), and [ZtIconv](../../../zt/src/ZtIconv.hh).
The existing predicates now govern overload participation even when callers
supply the constrained argument explicitly. The array and string comparison
friends retain the class-specific pointer parameters that distinguish them
across specializations.

All 17 Clang Debug Zt unit tests passed. Clang 21 and GCC 15 compile checks
confirmed that explicit integer arguments respect the character search and
iconv conversion predicates.

A fresh `zverify --module zt` scan covered 48 selected files and reported
zero findings, errors, or coverage gaps.
