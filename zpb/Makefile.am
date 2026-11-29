METASOURCES = AUTO
SUBDIRS = src test itest example
DIST_SUBDIRS = src test itest example interop
EXTRA_DIST = README.md

z_integration_targets = itest:test
if HAVE_PB_INTEROP
z_integration_targets += interop:canonical-test
endif

include $(top_srcdir)/scripts/module-tests.mk
