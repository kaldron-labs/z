if(Z_COMPONENT STREQUAL "fix_fmt")
  z_add_library(ZfixFmt
    EXPORTS ZfixFmt_EXPORTS
    SOURCES ZfixFmtLib.cc ZfixFmt.cc ZfixFrame.cc ZfixSBE.cc
    HEADERS ZfixFmtLib.hh ZfixFmt.hh ZfixFields.hh ZfixFrame.hh ZfixSBE.hh
      ZfixSBELayout.hh ZfixSBETime.hh)
else()
  z_add_library(Zfix
    EXPORTS Zfix_EXPORTS
    SOURCES ZfixLib.cc Zfix.cc ZfixSession.cc ZfixLinkState.cc ZfixRx.cc
      ZfixTxMsg.cc ZfixTx.cc ZfixLinkTx.cc ZfixRaw.cc ZfixIngress.cc ZfixTrace.cc ZfixWork.cc
      ZfixFIXPState.cc
    HEADERS ZfixLib.hh Zfix.hh ZfixIOBuf.hh ZfixWork.hh ZfixContext.hh ZfixDispatch.hh
      ZfixSession.hh ZfixHooks.hh ZfixLinkState.hh ZfixSeq.hh ZfixRxMsg.hh ZfixRx.hh
      ZfixRxFramer.hh ZfixWire.hh ZfixLink.hh ZfixNet.hh ZfixRaw.hh ZfixIngress.hh
      ZfixStats.hh ZfixTrace.hh ZfixTxMsg.hh ZfixTx.hh ZfixNotice.hh ZfixLinkTx.hh
      ZfixClient.hh ZfixServer.hh ZfixFIXP.hh ZfixFIXPState.hh
      ZfixFIXPLink.hh ZfixFIXPContext.hh ZfixFIXPRx.hh)
  add_subdirectory(../util "${PROJECT_BINARY_DIR}/zfix/util")
endif()
