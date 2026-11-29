# Automake keeps its complete recursion list for install, clean and dist.
all-recursive: private SUBDIRS =
all-local: production

z_make_parallelism = $(if $(filter -j% --jobserver%,$(MAKEFLAGS)),,-j8)

.PHONY: production production-graph production-ztc-libraries production-zum-library
production: config.h
	+$(MAKE) $(AM_MAKEFLAGS) $(z_make_parallelism) production-graph

z_production_targets = $(addprefix production-,$(SUBDIRS))
z_source_targets = $(filter-out production-zpkt,$(z_production_targets))
z_foundation = production-zv
z_storage = $(filter production-zdb_pq production-zdb_sqlite,$(z_production_targets)) production-zdf

.PHONY: $(z_production_targets)
production-graph: $(z_production_targets)

$(z_source_targets): production-%:
	+$(MAKE) $(AM_MAKEFLAGS) -C $*/src all

production-zpkt:
	+$(MAKE) $(AM_MAKEFLAGS) -C zpkt production

# The foundation is ordered by its library dependencies.
production-zm: production-zu
production-zt: production-zm
production-ze: production-zt
production-zf: production-ze
production-zi: production-zf
production-zv: production-zi

production-ztcp production-zdbus production-zpkt: $(z_foundation)
production-ztls: $(z_foundation) $(filter production-zdbus,$(z_production_targets))
production-zquic: production-ztcp production-ztls
production-zutcp: production-ztcp production-ztls production-zpkt
production-zfix: production-ztcp production-ztls $(filter production-zutcp,$(z_production_targets))
production-zhttp: production-zquic
production-zws production-zfb production-zpb: production-zhttp
production-zgrpc: production-zpb
production-zrest production-zjrpc: production-zws
production-zmcp: production-zjrpc

# Database libraries link Zfb in addition to the phase 14 prerequisites.
production-zdb: production-ztcp production-ztls production-zfb
production-zdb_pq production-zdb_sqlite production-zdf: production-zdb
production-zrl production-zgtk: production-ztcp production-ztls

# Stage libZum for the Ztc executables. Build zumd after Ztc is complete.
production-ztc-libraries: $(z_storage)
	+$(MAKE) $(AM_MAKEFLAGS) -C ztc/src lib-stage
production-zum-library: production-zfb
	+$(MAKE) $(AM_MAKEFLAGS) -C zum/src libZum.la
production-ztc: production-ztc-libraries production-zum-library production-zws
production-zum: production-ztc production-zrest
production-zdash: production-zum production-zgtk
