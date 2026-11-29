add_library(ZDeps::Solarflare INTERFACE IMPORTED GLOBAL)
if(DEFINED ENV{SF_CFLAGS} OR DEFINED ENV{SF_LIBS})
  if(NOT DEFINED ENV{SF_CFLAGS} OR "$ENV{SF_LIBS}" STREQUAL "")
    message(FATAL_ERROR "Set SF_CFLAGS and SF_LIBS together for the OpenOnload SDK")
  endif()
  separate_arguments(sf_compile_options UNIX_COMMAND "$ENV{SF_CFLAGS}")
  separate_arguments(sf_libraries UNIX_COMMAND "$ENV{SF_LIBS}")
  target_compile_options(ZDeps::Solarflare INTERFACE ${sf_compile_options})
  target_link_libraries(ZDeps::Solarflare INTERFACE ${sf_libraries})
else()
  find_path(Z_SF_INCLUDE_DIR etherfabric/vi.h REQUIRED)
  find_library(Z_SF_LIBRARY NAMES ciul REQUIRED)
  target_include_directories(ZDeps::Solarflare INTERFACE "${Z_SF_INCLUDE_DIR}")
  target_link_libraries(ZDeps::Solarflare INTERFACE "${Z_SF_LIBRARY}")
endif()

include(CMakePushCheckState)
cmake_push_check_state()
set(CMAKE_REQUIRED_LIBRARIES ZDeps::Solarflare)
string(APPEND CMAKE_REQUIRED_FLAGS " -fPIC")
list(APPEND CMAKE_REQUIRED_LINK_OPTIONS -shared LINKER:-z,defs)
check_cxx_source_compiles([=[
  #include <etherfabric/vi.h>
  #include <etherfabric/pd.h>
  #include <etherfabric/memreg.h>
  #include <etherfabric/capabilities.h>
  #include <etherfabric/efct_vi.h>
  extern "C" int z_sf_probe(int ifindex, void *base, size_t size) {
    ef_driver_handle driver;
    ef_pd pd;
    ef_vi vi;
    ef_memreg mem;
    int rc = ef_driver_open(&driver);
    if (rc < 0) return rc;
    rc = ef_pd_alloc(&pd, driver, ifindex, EF_PD_DEFAULT);
    if (rc < 0) return rc;
    rc = ef_vi_alloc_from_pd(&vi, driver, &pd, driver, -1, 512, 0,
      nullptr, driver, EF_VI_FLAGS_DEFAULT);
    if (rc < 0) return rc;
    return ef_memreg_alloc(&mem, driver, &pd, driver, base, size);
  }
  extern "C" int z_sf_datapath_probe(ef_driver_handle driver, ef_pd *pd, ef_vi *vi, unsigned id) {
    unsigned long extra, rx_ref;
    if (vi->compat_data || (pd->pd_flags & EF_PD_EXPRESS)) {
      if (!efct_vi_rxpkt_get(vi, id)) return -1;
      efct_vi_rxpkt_release(vi, id);
    }
    int rc = ef_vi_capabilities_get(driver, 1, EF_VI_CAP_EXTRA_DATAPATHS, &extra);
    if (rc < 0) return rc;
    rc = ef_pd_capabilities_get(driver, pd, driver, EF_VI_CAP_RX_REF, &rx_ref);
    if (rc < 0) return rc;
    return (extra & EF_VI_EXTRA_DATAPATH_EXPRESS) && rx_ref ?
      ef_vi_transmit_space_bytes(vi) : ef_eventq_capacity(vi);
  }
]=] Z_HAVE_SF_SHARED)
cmake_pop_check_state()
if(NOT Z_HAVE_SF_SHARED)
  message(FATAL_ERROR "Zpkt Solarflare requires matching OpenOnload ef_vi headers and a shared-module-compatible ciul")
endif()

z_add_packet_backend(Zpkt_sf SOURCES ZpktSfPlugin.cc ZpktSfNif.cc ZpktSfPool.cc
  ZpktSfQueue.cc ZpktSfLoop.cc
  HEADERS ZpktSfCf.hh ZpktSfNif.hh ZpktSfPool.hh ZpktSfQueue.hh ZpktSfLoop.hh)
target_link_options(Zpkt_sf PRIVATE LINKER:--exclude-libs,ALL LINKER:-z,defs)
target_link_libraries(Zpkt_sf PRIVATE ZDeps::Solarflare)
