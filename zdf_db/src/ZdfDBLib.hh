//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z DataFrame library main header

#ifndef ZdfDBLib_HH
#define ZdfDBLib_HH

#include <zof/ZuLib.hh>

#ifdef _WIN32

#ifdef ZdfDB_EXPORTS
#define ZdfDBAPI ZuExport_API
#define ZdfDBExplicit ZuExport_Explicit
#else
#define ZdfDBAPI ZuImport_API
#define ZdfDBExplicit ZuImport_Explicit
#endif
#define ZdfDBExtern extern ZdfDBAPI

#else

#define ZdfDBAPI ZuExport_API
#define ZdfDBExplicit ZuExport_Explicit
#define ZdfDBExtern extern ZdfDBAPI

#endif

#endif /* ZdfDBLib_HH */
