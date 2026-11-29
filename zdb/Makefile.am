METASOURCES = AUTO
SUBDIRS = src test itest example
DIST_SUBDIRS = src test itest example interop
EXTRA_DIST = bench/ZdbRepairBench.hh bench/README.md

z_integration_targets = itest:test
if HAVE_FB_INTEROP
z_integration_targets += interop:test
endif

include $(top_srcdir)/scripts/module-tests.mk
