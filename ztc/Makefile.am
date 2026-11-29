METASOURCES = AUTO
EXTRA_DIST = ztcagent.conf README.md
SUBDIRS = src test itest example
DIST_SUBDIRS = src test itest example interop

z_integration_targets = itest:test
if HAVE_FB_INTEROP
z_integration_targets += interop:test
endif

include $(top_srcdir)/scripts/module-tests.mk
