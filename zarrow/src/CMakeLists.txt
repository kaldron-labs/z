z_add_library(Zarrow
  EXPORTS Zarrow_EXPORTS
  SOURCES Zarrow.cc ZarrowWire.cc ZarrowConvert.cc ZarrowStream.cc ZarrowDictionary.cc ZarrowFile.cc ZarrowIPC.cc
  HEADERS ZarrowLib.hh Zarrow.hh
  PRIVATE_HEADERS Zarrow_.hh ZarrowWire.hh ZarrowIPC.hh ZarrowStream.hh)
