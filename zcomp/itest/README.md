# Zcomp loading tests

Select `Z_INTEGRATION_MODULES=zcomp`. Build `zcomp-integration-tests` and
run `ctest -R '^zcomp-integration$' --output-on-failure` from the configured
build directory. CTest passes the three build-tree module paths to
`ZcompLoadTest` through the suite environment.

The driver checks kind lookup, filename rejection, a missing module,
a conflict after binding, simultaneous plugin residency, distinct
instances, and reuse of one instance after finalizing the other.
