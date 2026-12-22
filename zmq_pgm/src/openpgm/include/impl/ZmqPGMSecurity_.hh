/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * portable security-enhanced CRT functions.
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

#ifndef ZmqPGMSecurity__HH
#define ZmqPGMSecurity__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#include <errno.h>
#include <stdio.h>
#include <stdarg.h>
#include <sys/types.h>
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMErrno_.hh>

namespace Zmq::PGMImpl {

#ifndef _TRUNCATE
#	define _TRUNCATE	(size_t)-1
#endif

static inline
errno_t
strncpyS (char *dest, size_t size, const char *src, size_t count)
{
#ifndef _CRT_SECURE_NO_WARNINGS
	if (_TRUNCATE == count) {
		strncpy (dest, src, size);
		if (size > 0)
			dest[size - 1] = 0;
		return 0;
	}
	strncpy (dest, src, count + 1);
	dest[count] = 0;
	return 0;
#else
	return strncpy_s (dest, size, src, count);
#endif
}

static inline int vsnprintfS (char*, size_t, size_t, const char*,
  va_list) __attribute__((format(printf, 4, 0)));

static inline
int
vsnprintfS (char *str, size_t size, size_t count, const char *format, va_list ap)
{
#if !defined( _WIN32 )
	if (_TRUNCATE == count) {
		const int retval = vsnprintf (str, size, format, ap);
		if (size > 0)
			str[size - 1] = 0;
		return retval;
	}
	const int retval = vsnprintf (str, count + 1, format, ap);
	str[count] = 0;
	return retval;
#elif !defined( _CRT_SECURE_NO_WARNINGS )
	if (_TRUNCATE == count) {
		const int retval = _vsnprintf (str, size, format, ap);
		if (size > 0)
			str[size - 1] = 0;
		return retval;
	}
	const int retval = _vsnprintf (str, count + 1, format, ap);
	str[count] = 0;
	return retval;
#else
	return _vsnprintf_s (str, size, count, format, ap);
#endif
}

#ifndef _CRT_SECURE_NO_WARNINGS
/* decl required for defining attributes */
static inline int snprintfS (char*, size_t, size_t, const char*,
  ...) __attribute__((format(printf, 4, 5)));

static inline
int
snprintfS (char *str, size_t size, size_t count, const char *format, ...)
{
	va_list ap;
	int retval;

	va_start (ap, format);
	retval = vsnprintfS (str, size, count, format, ap);
	va_end (ap);
	return retval;
}


#else
#	define snprintfS		_snprintf_s
#endif /* _CRT_SECURE_NO_WARNINGS */

static inline
char*
strerrorS (char *buffer, size_t size, int errnum)
{
#if   defined( _CRT_SECURE_NO_WARNINGS )
	if (0 != strerror_s (buffer, size, errnum))
		snprintfS (buffer, size, _TRUNCATE, ZmqPGM_TR("Unknown error #%d"), errnum);
	return buffer;
#elif defined( _WIN32 )
	strncpyS (buffer, size, strerror (errnum), _TRUNCATE);
	return buffer;
#elif defined( HAVE_GNU_STRERROR_R ) && defined( STRERROR_R_CHAR_P )
/* GNU-specific, failure is noted within buffer contents */
	return strerror_r (errnum, buffer, size);
#else
/* XSI-compliant */
	if (0 != strerror_r (errnum, buffer, size))
		snprintfS (buffer, size, _TRUNCATE, ZmqPGM_TR("Unknown error #%d"), errnum);
	return buffer;
#endif
}

static inline
errno_t
fopenS (FILE **pFile, const char *filename, const char *mode)
{
#ifndef _CRT_SECURE_NO_WARNINGS
	FILE* stream;

	if (NULL == (stream = fopen (filename, mode)))
		return errno;
	*pFile = stream;
	return 0;
#else
	return fopen_s (pFile, filename, mode);
#endif
}

/* Security-only APIs */

static inline
errno_t
dupenvS (char **buffer, size_t *count, const char* name)
{
#ifndef _CRT_SECURE_NO_WARNINGS
	const char *val = getenv (name);
/* not found */
	if (NULL == val) {
		*buffer = NULL;
		*count = 0;
		return 0;
	}
	*buffer = dupString (val);
/* out of memory */
	if (NULL == *buffer) {
		*buffer = NULL;
		*count = 0;
		return errno;	/* ENOMEM */
	}
	*count = strlen (*buffer) + 1;
	return 0;
#else
	char *pValue;
	const errno_t err = _dupenv_s (&pValue, count, name);
	if (err) return err;
	*buffer = dupString (pValue);
	free (pValue);
	return err;
#endif /* _CRT_SECURE_NO_WARNINGS */
}

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMSecurity__HH */
