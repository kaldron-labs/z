METASOURCES = AUTO
SUBDIRS = src test util interop itest bench

if LINUX
z_integration_targets = util:all interop:all itest:test itest:peer-test
endif

include $(top_srcdir)/scripts/module-tests.mk
