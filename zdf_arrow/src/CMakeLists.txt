z_add_library(ZdfArrow
  EXPORTS ZdfArrow_EXPORTS
  SOURCES ZdfArrow.cc ZdfArrowWire.cc ZdfArrowConvert.cc ZdfArrowStream.cc ZdfArrowDictionary.cc ZdfArrowFile.cc ZdfArrowIPC.cc
  HEADERS ZdfArrowLib.hh ZdfArrow.hh
  PRIVATE_HEADERS ZdfArrow_.hh ZdfArrowWire.hh ZdfArrowIPC.hh ZdfArrowStream.hh)
