//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Portable advanced error reporting.  In addition to a basic error code
// this module provides a domain code and a textual description of the error.
//
// Copyright (c) 2010-2011 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#include <errno.h>

#include <zof/ZmqPGMError.hh>

namespace Zmq::PGMImpl {

ZtEnumImplNS(ErrorDomain);
ZtEnumImplNS(ErrorCode);

ErrorCode::T errorFromErrno(const int from_errno)
{
  switch (from_errno) {
#ifdef EAFNOSUPPORT
  case EAFNOSUPPORT:
    return ErrorCode::AFNoSupport;
#endif

#ifdef EAGAIN
  case EAGAIN:
    return ErrorCode::Again;
#endif

#ifdef EBADF
  case EBADF:
    return ErrorCode::BadFD;
#endif

#ifdef ECONNRESET
  case ECONNRESET:
    return ErrorCode::ConnReset;
#endif

#ifdef EFAULT
  case EFAULT:
    return ErrorCode::Fault;
#endif

#ifdef EINTR
  case EINTR:
    return ErrorCode::Intr;
#endif

#ifdef EINVAL
  case EINVAL:
    return ErrorCode::Inval;
#endif

#ifdef EMFILE
  case EMFILE:
    return ErrorCode::MFile;
#endif

#ifdef ENFILE
  case ENFILE:
    return ErrorCode::NFile;
#endif

#ifdef ENODEV
  case ENODEV:
    return ErrorCode::NoDev;
#endif

#ifdef ENOENT
  case ENOENT:
    return ErrorCode::NoEnt;
#endif

#ifdef ENOMEM
  case ENOMEM:
    return ErrorCode::NoMem;
#endif

#ifdef ENONET
  case ENONET:
    return ErrorCode::NoNet;
#endif

#ifdef ENOPROTOOPT
  case ENOPROTOOPT:
    return ErrorCode::NoProtoOpt;
#endif

#ifdef ENOTUNIQ
  case ENOTUNIQ:
    return ErrorCode::NotUnique;
#endif

#ifdef ENXIO
  case ENXIO:
    return ErrorCode::NxIO;
#endif

#ifdef EPERM
  case EPERM:
    return ErrorCode::Perm;
#endif

#ifdef EPROTO
  case EPROTO:
    return ErrorCode::Proto;
#endif

#ifdef ERANGE
  case ERANGE:
    return ErrorCode::Range;
#endif

#ifdef EXDEV
  case EXDEV:
    return ErrorCode::XDev;
#endif

  default:
    return ErrorCode::Failed;
  }
}

} // namespace Zmq::PGMImpl
