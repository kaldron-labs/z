.DEFAULT_GOAL := all
.NOTPARALLEL:
z_source_dir := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
z_entry_dir := $(abspath $(dir $(firstword $(MAKEFILE_LIST))))
ifneq ($(z_entry_dir),$(z_source_dir))
  z_entry_path := $(subst /, ,$(patsubst $(z_source_dir)/%,%,$(z_entry_dir)))
  z_make_module := $(word 1,$(z_entry_path))
  z_make_suite := $(word 2,$(z_entry_path))
endif
Z_BUILD_DIR ?= $(z_source_dir)-build/gcc-release
z_make_parallelism = $(if $(filter -j% --jobserver%,$(MAKEFLAGS)),,-j8)

.PHONY: all test itest z-cmake-all z-cmake-test z-cmake-itest
all test itest:
	$(MAKE) $(z_make_parallelism) z-cmake-$@

z-cmake-all z-cmake-test z-cmake-itest:
	sh "$(z_source_dir)/scripts/cmake-make" "$(@:z-cmake-%=%)" "$(Z_BUILD_DIR)" \
	  "$(z_make_module)" "$(z_make_suite)"
