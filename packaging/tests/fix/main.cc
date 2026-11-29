//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZfixFrame.hh>
#ifdef Z_FIX_SESSION
#include <zlib/ZfixLib.hh>
#endif

int main()
{
  auto result = Zfix::Fmt::frame({});
  if (result.state != Zfix::Fmt::FrameState::Incomplete) return 1;
#ifdef Z_FIX_SESSION
  if (ZfixLib[0] != '@') return 2;
#endif
}
