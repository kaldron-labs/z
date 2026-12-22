/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * i18n & l10n support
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

#ifndef ZmqPGMI18n__HH
#define ZmqPGMI18n__HH

#ifdef HAVE_GETTEXT
#	include <libintl.h>
#	define ZmqPGM_TR(String) dgettext (GETTEXT_PACKAGE, String)
#else
#	define ZmqPGM_TR(String) (String)
#endif

#endif /* ZmqPGMI18n__HH */
