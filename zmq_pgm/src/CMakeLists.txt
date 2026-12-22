add_library(ZmqPGM MODULE
  ZmqPGM.cc
  ZmqPGMChecksum.cc
  ZmqPGMCxn.cc
  ZmqPGMError.cc
  ZmqPGMGSI.cc
  ZmqPGMGaloisTables.cc
  ZmqPGMHistogram.cc
  ZmqPGMMD5.cc
  ZmqPGMNet.cc
  ZmqPGMPacketParse.cc
  ZmqPGMRateControl.cc
  ZmqPGMRecv.cc
  ZmqPGMReedSolomon.cc
  ZmqPGMRx.cc
  ZmqPGMRxDatagram.cc
  ZmqPGMRxWindow.cc
  ZmqPGMSource.cc
  ZmqPGMTSI.cc
  ZmqPGMTimer.cc
  ZmqPGMTx.cc
  ZmqPGMTxWindow.cc
  ZmqPGMVersion.cc)

foreach(header IN ITEMS
  ZmqPGM.hh
  ZmqPGMChecksum.hh
  ZmqPGMCxn.hh
  ZmqPGMError.hh
  ZmqPGMFixed.hh
  ZmqPGMGSI.hh
  ZmqPGMGalois.hh
  ZmqPGMHistogram.hh
  ZmqPGMIP.hh
  ZmqPGMMD5.hh
  ZmqPGMMsgVec.hh
  ZmqPGMPacket.hh
  ZmqPGMPacketState.hh
  ZmqPGMRateControl.hh
  ZmqPGMReedSolomon.hh
  ZmqPGMRx.hh
  ZmqPGMRxWindow.hh
  ZmqPGMSeqList.hh
  ZmqPGMTSI.hh
  ZmqPGMTime.hh
  ZmqPGMTxWindow.hh
  ZmqPGMTypes.hh
  ZmqPGMVersion.hh)
  z_stage_header("${header}")
endforeach()

z_target_build_options(ZmqPGM)
target_link_libraries(ZmqPGM PRIVATE Z::mq)

target_compile_definitions(ZmqPGM PRIVATE USE_GALOIS_MUL_LUT)

if(WIN32)
  set_target_properties(ZmqPGM PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
  install(TARGETS ZmqPGM LIBRARY DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT mq_pgm)
else()
  set_target_properties(ZmqPGM PROPERTIES INSTALL_RPATH "$ORIGIN")
  install(TARGETS ZmqPGM LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT mq_pgm)
endif()
install(FILES ../COPYING ../LICENSE ../README.md ../PROVENANCE.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/zmq_pgm" COMPONENT mq_pgm)
