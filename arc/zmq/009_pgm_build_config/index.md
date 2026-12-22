# 009 · OpenPGM build configuration

Removed the configuration template, 35 guarded includes and unused
build flags. The [module build](../../../zmq_pgm/src/CMakeLists.txt)
initially retained a private definition for the GNU `strerror_r` signature.
The migration to Ze diagnostics removed its last consumer and the check.
The independent OpenPGM peer keeps its own configuration.

The initial cleanup retained the checks for `alloca.h`, `getifaddrs` and
`getnetent`. Concurrent changes removed their consumers and the checks.

Rebuilt the combined changes in `build/mq`. All six `zmq_pgm-unit` cases
passed with local socket access. The generated Ninja build no longer
references the configuration header.
