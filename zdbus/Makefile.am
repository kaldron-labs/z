METASOURCES = AUTO
if LINUX
SUBDIRS = src test util itest example interop
else
SUBDIRS =
endif
DIST_SUBDIRS = src test util itest example interop

if LINUX
z_integration_targets = util:all itest:test
if HAVE_DBUS
z_integration_targets += interop:test
endif
else
z_unit_dirs =
z_module_production_dirs =
endif

include $(top_srcdir)/scripts/module-tests.mk
