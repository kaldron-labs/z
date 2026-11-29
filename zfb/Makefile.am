METASOURCES = AUTO
SUBDIRS = src test itest
DIST_SUBDIRS = src test itest interop
EXTRA_DIST = README.md

z_integration_targets = itest:test
if HAVE_FB_INTEROP
z_integration_targets += interop:test
endif

include $(top_srcdir)/scripts/module-tests.mk
