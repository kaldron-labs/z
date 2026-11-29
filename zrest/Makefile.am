METASOURCES = AUTO
SUBDIRS = src test itest example interop

if HAVE_GO
z_integration_targets = interop:all itest:test
else
z_integration_targets = itest:test
endif

include $(top_srcdir)/scripts/module-tests.mk
