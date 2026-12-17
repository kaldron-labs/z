//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Loadable byte compression library exports

#ifndef ZcompLib_HH
#define ZcompLib_HH

#include <zof/ZuLib.hh>

#if defined(_WIN32) && !defined(Zcomp_EXPORTS)
#define ZcompAPI ZuImport_API
#else
#define ZcompAPI ZuExport_API
#endif

#endif /* ZcompLib_HH */
