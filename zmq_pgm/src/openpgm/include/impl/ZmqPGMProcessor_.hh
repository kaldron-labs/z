/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * Processor macros for cross-platform, cross-compiler froyo.
 *
 * Copyright (c) 2010 Miru Limited.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifndef ZmqPGMProcessor__HH
#define ZmqPGMProcessor__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


/* Memory prefetch */
#if defined( __SUNPRO_C ) || defined( __SUNPRO_CC )
#	include <sun_prefetch.h>

#	define ZmqPGM_PREFETCH(addr)	sun_prefetch_read_many ((void*)addr)
#	define ZmqPGM_PREFETCHW(addr)	sun_prefetch_write_many (addr)

#elif defined(__GNUC__) && (__GNUC__ > 2) && defined(__OPTIMIZE__)

#	define ZmqPGM_PREFETCH(addr)	__builtin_prefetch (addr, 0 /* read */, \
  0 /* no temporal locality */)
#	define ZmqPGM_PREFETCHW(addr)	__builtin_prefetch (addr, 1 /* write */, \
  3 /* high temporal */)

#else

#	define ZmqPGM_PREFETCH(addr)	static_cast<void>(addr)
#	define ZmqPGM_PREFETCHW(addr)	static_cast<void>(addr)

#endif

#endif /* ZmqPGMProcessor__HH */
