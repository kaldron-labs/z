# https://www.postgresql.org/docs/current/extend-pgxs.html

PG_CONFIG = pg_config

extension_version = 1

EXTENSION = zof
MODULE_big = $(EXTENSION)
OBJS = zdecimal.o ztime.o zbitmap.o magic.o
PKG_CONFIG ?= pkg-config
ZU_CPPFLAGS ?= $(shell $(PKG_CONFIG) --cflags Zu)
ZU_LIBS ?= $(shell $(PKG_CONFIG) --libs Zu)
PG_CPPFLAGS = $(ZU_CPPFLAGS)
SHLIB_LINK = $(ZU_LIBS)
DATA_built = $(EXTENSION)--$(extension_version).sql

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

$(EXTENSION)--$(extension_version).sql: zdecimal.sql ztime.sql zbitmap.sql
	cat $^ >$@
