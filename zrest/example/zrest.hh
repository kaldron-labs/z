//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zrest_HH
#define zrest_HH

#include <zof/ZuString.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>

#include <zof/ZtString.hh>

#include <zof/ZfJSON.hh>

enum { Port = 8080 };
using EchoPath = ZuStringT<"/echo">;

struct Message : public ZmHeap<Message>, public ZmObject {
friend inline ZuStringT<"zrest.Message"> ZmHeapID(Message *);

  ZtString<ZtStringHeapID<"zrest.Text">>	text;
};
ZfStruct(, (Message, JSON), (text, (Required), String));

#endif /* zrest_HH */
