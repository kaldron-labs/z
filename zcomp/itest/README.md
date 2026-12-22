# Zcomp loading tests

Select `Z_ITEST_MODULES=zcomp`. Build `zcomp-itest-tests` and
run `ctest -R '^zcomp-itest$' --output-on-failure` from the configured
build directory. CTest passes the three build-tree module paths to
`ZcompLoadTest` through the suite environment.

The driver checks kind lookup, filename rejection, a missing module,
a conflict after binding, simultaneous plugin residency, distinct
instances, and reuse of one instance after finalizing the other.
