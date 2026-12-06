//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// multiplexer configuration from ZfCf

#ifndef ZiMxConfig_HH
#define ZiMxConfig_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <limits.h>

#include <zof/ZiMultiplex.hh>
#include <zof/ZiThreadParams.hh>
#include <zof/ZfCf.hh>

ZfStruct(ZiAPI, (ZiCxnOptions, Cf),
  ((options, AliasFn, flags, flags),
    (Mutable, (Flags<ZiCxnFlags::Map>)),	UInt32),
  ((ttl, Fn),	(Mutable, (Range<0U, 255>)),	UInt32));

using ZiSchedTP = ZmSchedTParams;
ZfStruct(ZiAPI, (ZiSchedTP, Cf),
  ((isolated, Fn),	(Mutable),					Bool),
  ((name, Fn),		(Mutable),					String),
  ((stackSize, Fn),	(Mutable, (Range<0U, INT_MAX>)),		UInt32),
  ((priority, Fn),	(Mutable, (Enum<ZmThreadPriority::Map>)),	Int32),
  ((partition, Fn),	(Mutable, (Range<0U, INT_MAX>)),		UInt32),
  ((cpuset, Fn),	(Mutable),					String),
  ((detached, Fn),	(Mutable),					Bool));

using ZiSchedP = ZmSchedParams;
ZfStruct(ZiAPI, (ZiSchedP, Cf),
  ((nThreads, Fn),	(Mutable, (Range<1U, 1024U>)),			UInt32),
  ((stackSize, Fn),	(Mutable, (Range<16384U, INT_MAX>)),		UInt32),
  ((priority, Fn),	(Mutable, (Enum<ZmThreadPriority::Map>)),	Int32),
  ((partition, Fn),	(Mutable),					UInt32),
  ((quantum, Fn),	(Mutable),					Time),
  ((queueSize, Fn),	(Mutable, (Range<8192U, INT_MAX>)),		UInt32),
  ((ll, Fn),		(Mutable),					Bool),
  ((spin, Fn),		(Mutable, (Range<0U, INT_MAX>)),		UInt32),
  ((timeout, Fn),	(Mutable, (Range<0U, 3600U>)),			UInt32),
);

using ZiMxP = ZiMxParams;
ZfStruct(ZiAPI, (ZiMxP, Cf),
  ((rxThread, AliasFn, rxThreadID, rxThread), (Mutable),	String),
  ((txThread, AliasFn, txThreadID, txThread), (Mutable),	String),
#ifdef ZiMultiplex_EPoll
  ((epollMaxFDs, Fn),	(Mutable, (Range<1U, 100000U>)),	UInt32),
#endif
  ((rxQuantum, Fn),	(Mutable, (Range<1U, UINT_MAX>)),		UInt32),
  ((txQuantum, Fn),	(Mutable, (Range<1U, UINT_MAX>)),		UInt32),
  ((rxBufSize, Fn),	(Mutable, (Range<0U, INT_MAX>)),	UInt32),
  ((txBufSize, Fn),	(Mutable, (Range<0U, INT_MAX>)),	UInt32)
#if ZiMultiplex_DEBUG
  ,
  ((trace, Fn),		(Mutable),				Bool),
  ((debug, Fn),		(Mutable),				Bool),
  ((frag, Fn),		(Mutable),				Bool),
  ((yield, Fn),		(Mutable),				Bool)
#endif
);

inline ZiIP ZiIP_load(const ZfCf::AnyNode *cf)
{
  if (!cf->has<ZfCf::AnyNode::String>())
    throw ZfCf_EXCEPT(ZfCfError::badType(cf, "string"));
  return ZiIP{cf->data<ZfCf::AnyNode::String>()};
}

ZiAPI void ZiCxnFields_load(const ZfCf::AnyNode *, const ZfCf::AnyNode *(&lookup)[2]);

inline ZiCxnOptions ZiCxnOptions_load(
  const ZfCf::AnyNode *cf, ZiCxnOptions options = {})
{
  if (!cf) return options;
  ZfCf::handler<ZiCxnOptions>(cf).update(options);
  if (options.multicast()) {
    const ZfCf::AnyNode *lookup[2]{};
    ZiCxnFields_load(cf, lookup);
    if (lookup[0]) options.mif(ZiIP_load(lookup[0]));
    if (auto mreqs = lookup[1]) {
	if (!mreqs->has<ZfCf::AnyNode::Object>())
	  throw ZfCf_EXCEPT(ZfCfError::badType(mreqs, "object"));
	for (auto &field: mreqs->data<ZfCf::AnyNode::Object>()) {
	  auto &mreq = field.p<1>();
	  if (!mreq->has<ZfCf::AnyNode::Object>())
	    throw ZfCf_EXCEPT(ZfCfError::badType(mreq, "object"));
	  const ZfCf::AnyNode *interfaceNode = nullptr;
	  for (auto &f: mreq->data<ZfCf::AnyNode::Object>())
	    if (f.p<0>() == "interface") interfaceNode = f.p<1>().ptr();
	  if (!interfaceNode)
	    throw ZfCf_EXCEPT(ZfCfError::required(mreq, "interface"));
	  ZiIP addr{field.p<0>()}, mif{ZiIP_load(interfaceNode)};
	  if (!addr || !addr.multicast())
	    throw ZeEXCEPT(Error, "ZiCxnOptions_load", ([
	      key = ZfCfError::fullKey(field.p<1>()), addr
	    ](auto &s) {
	      s << '"' << key << "\" invalid multicast IP " << addr;
	    }));
	  options.mreq(ZiMReq(addr, mif));
	}
      }
    }
  return options;
}

inline ZiMxParams ZiMxParams_load(
  ZuCSpan id, const ZfCf::AnyNode *cf, ZiMxParams params = {})
{
  ZmSchedParams &sched = params.scheduler();
  sched.id(id);
  if (!cf) return params;

  ZfCf::handler<ZmSchedParams>(cf).update(sched);
  const ZfCf::AnyNode *threads = nullptr;
  for (auto &field: cf->data<ZfCf::AnyNode::Object>())
    if (field.p<0>() == "threads") threads = field.p<1>().ptr();
  if (threads) {
      if (!threads->has<ZfCf::AnyNode::Object>())
	throw ZfCf_EXCEPT(ZfCfError::badType(threads, "object"));
      for (auto &field: threads->data<ZfCf::AnyNode::Object>()) {
	auto key = ZuCSpan{field.p<0>()};
	auto parsed = ZuBox<unsigned>::eov(key);
	unsigned sid = sched.sid(key);
	if ((parsed.p<0>() > 0 &&
	     (parsed.p<0>() != int(key.length()) || !parsed.p<1>())) ||
	    !sid || sid > sched.nThreads())
	  throw ZeEXCEPT(Error, "ZiMxParams", ([
	    key = ZfCfError::fullKey(field.p<1>()),
	    value = ZeString{field.p<0>()}, max = sched.nThreads()
	  ](auto &s) {
	    s << '"' << key << "\": invalid scheduler SID or name \"" <<
	      value << "\"; expected [1, " << max <<
	      "] or a configured thread name";
	  }));
	ZfCf::handler<ZmSchedTParams>(field.p<1>()).update(sched.thread(sid));
      }
    }
  ZfCf::handler<ZiMxParams>(cf).update(params);
  return params;
}

#endif /* ZiMxConfig_HH */
