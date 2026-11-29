.DEFAULT_GOAL := all
.NOTPARALLEL:
Z_BUILD_DIR ?= $(CURDIR)-build/gcc-release
z_make_parallelism = $(if $(filter -j% --jobserver%,$(MAKEFLAGS)),,-j8)

.PHONY: all test itest z-cmake-all z-cmake-test z-cmake-itest
all test itest:
	$(MAKE) $(z_make_parallelism) z-cmake-$@

z-cmake-all z-cmake-test z-cmake-itest:
	sh scripts/cmake-make "$(@:z-cmake-%=%)" "$(Z_BUILD_DIR)"
