.DEFAULT_GOAL := all
.NOTPARALLEL:
z_source_dir := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
z_entry_dir := $(abspath $(dir $(firstword $(MAKEFILE_LIST))))
ifneq ($(z_entry_dir),$(z_source_dir))
  z_entry_path := $(subst /, ,$(subst $(z_source_dir)/,,$(z_entry_dir)))
  z_make_module := $(word 1,$(z_entry_path))
  z_make_suite := $(word 2,$(z_entry_path))
endif
z_make_parallelism = $(if $(filter -j% --jobserver%,$(MAKEFLAGS)),,-j8)

.PHONY: all install test itest pkg clean distclean
.PHONY: z-cmake-all z-cmake-install z-cmake-test z-cmake-itest z-cmake-pkg
clean distclean:
	sh "$(z_source_dir)/scripts/cmake-make" "$@" "$(Z_BUILD_DIR)"

all install test itest pkg:
	$(MAKE) $(z_make_parallelism) z-cmake-$@

z-cmake-all z-cmake-install z-cmake-test z-cmake-itest z-cmake-pkg:
	sh "$(z_source_dir)/scripts/cmake-make" "$(@:z-cmake-%=%)" "$(Z_BUILD_DIR)" \
	  "$(z_make_module)" "$(z_make_suite)"
