# FIX load mapping compiler warning

Clang reported `-Wunused-lambda-capture` for the order specialization of
`ZfixLoad::mapping`. The selection lambda now takes the message by const
reference. Report instantiations still use the original order ID to choose the
render facet. [FIX load mapping](../../../zfix/util/load_fix.hh)

The Clang debug production rebuild completed without warnings. The
`ZfixLoadFIXTest` target passed, and the final `make` reported
`ninja: no work to do.`
