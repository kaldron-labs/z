/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM socket buffers
 *
 * Copyright (c) 2006-2011 Miru Limited.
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

#ifdef ZmqPGM_HAVE_CONFIG
#	include <ZmqPGMConfig.hh>
#endif
#include <impl/ZmqPGMFramework_.hh>
#include <pgm/ZmqPGMPacketBuf.hh>

namespace Zmq::PGMImpl {

void
PacketBuf::over_panic(const uint16_t length) const
{
	ZmqPGM_FATAL ("skput:over: %u put:%u",
		    len, length);
	ZmAssert(false);
}

void
PacketBuf::under_panic(const uint16_t length) const
{
	ZmqPGM_FATAL ("skput:under: %u put:%u",
		    len, length);
	ZmAssert(false);
}

#ifndef SKB_DEBUG
bool
PacketBuf::is_valid() const
{
	return true;
}
#else
bool
PacketBuf::is_valid() const
{
	/* link_ */
/* socket */
	if (!(NULL != sock)) return false;
/* tstamp */
	if (!(tstamp > 0)) return false;
/* tsi */
/* sequence can be any value */
/* len can be any value */
/* zero_padded can be any value */
/* gpointers */
	if (!(NULL != head)) return false;
	if (head != (backing ? static_cast<const void*>(backing->data()) :
	  this + 1)) return false;
	if (!(NULL != data)) return false;
	if (!((const char*)data >= (const char*)head)) return false;
	if (!(NULL != tail)) return false;
	if (!((const char*)tail >= (const char*)data)) return false;
	if (!(len == (char*)tail - (const char*)data)) return false;
	if (!(NULL != end)) return false;
	if (!((const char*)end >= (const char*)tail)) return false;
/* pgm_header */
	if (pgmHeader) {
		if (!((const char*)pgmHeader >= (const char*)head)) return false;
		if (!((const char*)pgmHeader + sizeof(struct Header) <= (const char*)tail)) return
		  false;
		if (!(NULL != dataHeader)) return false;
		if (!((const char*)dataHeader >= (const char*)pgmHeader +
		  sizeof(struct Header))) return false;
		if (!((const char*)dataHeader <= (const char*)tail)) return false;
		if (fragmentOpt) {
			if (!((const char*)fragmentOpt > (const char*)dataHeader)) return false;
			if (!((const char*)fragmentOpt + sizeof(struct OptFragment) < (const
			  char*)tail)) return false;
/* of_apdu_first_sqn can be any value */
/* of_frag_offset */
			if (!(of_frag_offset() < of_apdu_len())) return false;
/* of_apdu_len can be any value */
		}
		if (!(PacketType::ODATA == pgmHeader->type || PacketType::RDATA ==
		  pgmHeader->type)) return false;
/* FEC broken */
		if (!(0 == (pgmHeader->options & PacketFlags::Parity()))) return false;
		if (!(0 == (pgmHeader->options & PacketFlags::VariableLength()))) return false;
	} else {
		if (!(NULL == dataHeader)) return false;
		if (!(NULL == fragmentOpt)) return false;
	}
/* truesize */
	if (!(truesize >= sizeof(struct PacketBuf*) + len)) return false;
	if (!(truesize == (sizeof(PacketBuf) + ((const char*)end -
	  (const char*)head)))) return false;
/* users */
	if (refCount() <= 0) return false;
	return true;
}
#endif /* SKB_DEBUG */

/* eof */

} // namespace Zmq::PGMImpl
