//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Native Arrow interchange library exports

#ifndef ZarrowLib_HH
#define ZarrowLib_HH

#include <zof/ZuLib.hh>

#if defined(_WIN32) && !defined(Zarrow_EXPORTS)
#define ZarrowAPI ZuImport_API
#else
#define ZarrowAPI ZuExport_API
#endif

#endif /* ZarrowLib_HH */
