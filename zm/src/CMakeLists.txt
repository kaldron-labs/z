if(WIN32)
  set(z_mt_libs atomic mincore)
  set(z_mt_pc_libs -latomic -lmincore)
else()
  set(z_mt_libs PkgConfig::ZCK Threads::Threads atomic rt)
  set(z_mt_pc_libs -pthread -latomic -lrt)
  set(z_mt_pc_requires "ck >= 0.6")
endif()
z_add_library(Zm
  EXPORTS ZM_EXPORTS
  PC_REQUIRES ${z_mt_pc_requires} "hwloc >= 2"
  PC_LIBS -liberty ${z_mt_pc_libs}
  PC_LIBS_PRIVATE -lbfd
  SOURCES
    ZmHeap.cc
    ZmAssert.cc
    ZmBackTrace.cc
    ZmGlobal.cc
    ZmHashMgr.cc
    ZmLib.cc
    ZmLock.cc
    ZmObjectDebug.cc
    ZmRandom.cc
    ZmRing.cc
    ZmScheduler.cc
    ZmSingleton.cc
    ZmSpecific.cc
    ZmTime.cc
    ZmThread.cc
    ZmTrap.cc
    ZtcQueue.cc
    ZtcHeap.cc
    ZtcHash.cc
  HEADERS
    ZmAssert.hh
    ZmAtomic.hh
    ZmAlloc.hh
    ZmScratch.hh
    ZmAllocator.hh
    ZmHeap.hh
    ZmVHeap.hh
    ZmBackTrace.hh
    ZmBackTrace_.hh
    ZmBackTrace_print.hh
    ZmBackTracer.hh
    ZmBackoff.hh
    ZmBitmap.hh
    ZmBlock.hh
    ZmCleanup.hh
    ZmCondition.hh
    ZmQueue.hh
    ZmContext.hh
    ZmFn.hh
    ZmFn_.hh
    ZmGlobal.hh
    ZmGuard.hh
    ZmHash.hh
    ZmHashMgr.hh
    ZmNode.hh
    ZmNodeFn.hh
    ZmLHash.hh
    ZmLib.hh
    ZmList.hh
    ZmLock.hh
    ZmLockTraits.hh
    ZmNoLock.hh
    ZmObject.hh
    ZmObjectDebug.hh
    ZmPolymorph.hh
    ZmPLock.hh
    ZmPQueue.hh
    ZmPlatform.hh
    ZmRBTree.hh
    ZmRWLock.hh
    ZmRandom.hh
    ZmRef.hh
    ZmRing.hh
    ZmRingFn.hh
    ZmScheduler.hh
    ZmSemaphore.hh
    ZmSingleton.hh
    ZmSpecific.hh
    ZmSpinLock.hh
    ZmThread.hh
    ZmTime.hh
    ZmTimeInterval.hh
    ZmTimeout.hh
    ZmTopology.hh
    ZmTrap.hh
    ZmEngine.hh
    ZmCache.hh
    ZmCacheStats.hh
    ZmDemangle.hh
    ZmPolyHash.hh
    ZmPolyCache.hh
    ZmCodec.hh
    ZmLocal.hh
    ZmStack.hh
    ZmStackAvail.hh
    ZtcTypes.hh
    ZtcHash.hh
    ZtcHeap.hh
    ZtcQueue.hh
    ZtcThread.hh
)
target_link_libraries(Zm PUBLIC PkgConfig::ZHwloc ZDeps::Libiberty ${z_mt_libs}
  PRIVATE ZDeps::Bfd ${CMAKE_DL_LIBS})
install(FILES LICENSE.MersenneTwister DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzframework-m"
  COMPONENT runtime-m)
