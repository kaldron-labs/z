# https://www.postgresql.org/docs/current/extend-pgxs.html

PG_CONFIG = pg_config

extension_version = 0

EXTENSION = libz
MODULE_big = libz
OBJS = zdecimal.o ztime.o zbitmap.o magic.o
ZU_SRCDIR ?= ../../../zu/src
ZU_BUILDDIR ?= ../../../zu/src
ZU_LIBS ?= -L"$(ZU_BUILDDIR)/.libs" -lZu
PG_CPPFLAGS = -I"$(ZU_SRCDIR)"
SHLIB_LINK = $(ZU_LIBS)
DATA_built = libz--$(extension_version).sql

REGRESS = init zdecimal ztime zbitmap drop
REGRESS_OPTS = --inputdir=test

#EXTRA_CLEAN += 

# PGXS retains the server configure compiler's options. Match this extension's
# actual compiler, and preserve printf checking when the server used GCC.
ifneq ($(findstring __clang__,$(shell $(CC) -dM -E - < /dev/null)),)
PG_CPPFLAGS += -Dgnu_printf=printf
PG_CFLAGS += -Wno-unknown-warning-option
endif

PGXS := $(shell $(PG_CONFIG) --pgxs)
include $(PGXS)

libz--$(extension_version).sql: zdecimal.sql ztime.sql zbitmap.sql
	cat $^ >$@
