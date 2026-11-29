add_library(ZpktAfpCore STATIC ZpktAfpPool.cc ZpktAfpNif.cc)
set_target_properties(ZpktAfpCore PROPERTIES POSITION_INDEPENDENT_CODE ON)
z_target_build_options(ZpktAfpCore)
target_link_libraries(ZpktAfpCore PRIVATE Zpkt)

z_add_packet_backend(Zpkt_afp SOURCES ZpktAfp.cc HEADERS ZpktAfpPool.hh ZpktAfpNif.hh ZpktAfpCf.hh)
target_link_libraries(Zpkt_afp PRIVATE ZpktAfpCore)
