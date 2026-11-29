include $(top_srcdir)/scripts/test-logdir.mk

z_unit_dirs ?= test
z_module_production_dirs ?= src

.PHONY: test itest module-test-production
test itest: $(if $(z_make_production_ready),,module-test-production)

module-test-production:
	@for subdir in $(z_module_production_dirs); do \
	  $(MAKE) $(AM_MAKEFLAGS) -C $$subdir all || exit $$?; \
	done

# Directory and target pairs, in the order they must run.
test:
	@for subdir in $(z_unit_dirs); do \
	  $(MAKE) $(AM_MAKEFLAGS) -C $$subdir test || exit $$?; \
	done

itest:
	@for entry in $(z_integration_targets); do \
	  $(MAKE) $(AM_MAKEFLAGS) -C "$${entry%:*}" "$${entry#*:}" || exit $$?; \
	done
