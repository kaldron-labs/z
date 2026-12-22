/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * basic message reporting.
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

#ifndef ZmqPGMMessages__HH
#define ZmqPGMMessages__HH

#include <inttypes.h>
#include <zof/ZiLog.hh>

namespace Zmq::PGMImpl {
void logMessage(int severity, const char *format, ...) __attribute__((format(printf, 2, 3)));
}

#define ZmqPGM_LOG_(severity, ...) \
  do { \
    if (ZiLog::level() <= Ze::severity) \
      Zmq::PGMImpl::logMessage(Ze::severity, __VA_ARGS__); \
  } while (false)

#ifdef ZmqPGM_DEBUG
#define ZmqPGM_LOG_DEBUG(...) ZmqPGM_LOG_(Debug, __VA_ARGS__)
#else
#define ZmqPGM_LOG_DEBUG(...) do { } while (false)
#endif

#define ZmqPGM_TRACE(role, ...) ZmqPGM_LOG_(Debug, __VA_ARGS__)
#define ZmqPGM_MINOR(...) ZmqPGM_LOG_(Debug, __VA_ARGS__)
#define ZmqPGM_INFO(...) ZmqPGM_LOG_(Info, __VA_ARGS__)
#define ZmqPGM_WARN(...) ZmqPGM_LOG_(Warning, __VA_ARGS__)
#define ZmqPGM_ERROR(...) ZmqPGM_LOG_(Error, __VA_ARGS__)
#define ZmqPGM_FATAL(...) ZmqPGM_LOG_(Fatal, __VA_ARGS__)

#endif
