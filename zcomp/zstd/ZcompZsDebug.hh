/* ******************************************************************
 * debug
 * Part of FSE library
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * You can contact the author at :
 * - Source repository : https://github.com/Cyan4973/FiniteStateEntropy
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 ****************************************************************** */

#ifndef ZcompZsDebug_HH
#define ZcompZsDebug_HH

#define DEBUG_STATIC_ASSERT(c) (void)sizeof(char[(c) ? 1 : -1])

#ifndef DEBUGLEVEL
#define DEBUGLEVEL 0
#endif
#if DEBUGLEVEL >= 1
#include <assert.h>
#elif !defined(assert)
#define assert(condition) ((void)0)
#endif

#define RAWLOG(l, ...) \
  do { \
  } while (0)
#define DEBUGLOG(l, ...) \
  do { \
  } while (0)

#endif /* ZcompZsDebug_HH */
