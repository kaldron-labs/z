//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdash_module_HH
#define zdash_module_HH

#include <stdint.h>
#include <gtk/gtk.h>
#include <zof/ZuSpan.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmScheduler.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZiIOBuf.hh>

namespace ZDash {

// GTK-owned view of a publisher; identity is valid until its source retires.
struct SourceView {
  const void *identity = nullptr;
  uint64_t generation = 0;
  unsigned count = 0;
  int row = -1;
  int rag = 0;
};

struct ModuleRun {
  ZmScheduler *sched = nullptr;
  unsigned sid = 0;
  ZmFn<bool()> active;

  template <typename L>
  void operator ()(L &&l) const {
    sched->run([active = active, l = ZuFwd<L>(l)]() mutable {
      if (active()) l();
    }, sid);
  }
};

// Calls ending in _ require the indicated owner. Posted work must not outlive
// the session; closing is delivered on GTK after Rx and refresh work drain.
struct ModuleHost {
  ModuleRun rxRun;
  ModuleRun gtkRun;
  ZmFn<ZmRef<ZiIOBuf>()> request_;		// Rx
  ZmFn<uint64_t(ZuCSpan, ZuCSpan, unsigned)> subscription_;	// Rx
  ZmFn<bool(ZuBSpan, bool)> receive_;		// Rx; bool selects subscription filter
  ZmFn<SourceView(ZuCSpan, ZuCSpan)> source_;	// GTK
  ZmFn<unsigned()> pending_;			// GTK
  ZmFn<void()> stop;				// any thread
  GtkTreeModel *model = nullptr;		// GTK
  GtkWindow *window = nullptr;			// GTK
  GtkWidget *browser = nullptr;		// GTK
  ZmFn<bool(GtkTreeIter)> select_;		// GTK; reveal canonical row
  ZmFn<const void *(GtkTreeIter)> identity_;	// GTK
  ZmFn<bool(GtkTreeIter)> zombie_;		// GTK
  ZmFn<GtkButton *()> action_;		// GTK
  ZmFn<const void *()> selected_;		// GTK
  ZmFn<bool(GtkTreeIter, bool)> expand_;	// GTK
  ZmFn<bool(GtkTreeIter)> expanded_;	// GTK
  ZmFn<GtkWidget *(GtkTreeIter)> header_;	// GTK; visible disclosure
  ZmFn<GtkTreeView *(GtkTreeIter)> table_;	// GTK; visible row run
  GtkTreeView *details = nullptr;		// GTK
  int publisherCol = 0;
  int deviceCol = 0;
};

struct ModuleSession {
  ZuCSpan token;
  unsigned timeout = 0;
  bool hidden = false;
  bool offline = false;
  bool online = false;
  ZmFn<bool(ModuleSession &)> session; // main; one shot, returns after drain
  ZmFn<void(const ModuleHost &)> ready;	// GTK
  ZmFn<void(ZuBSpan)> requested;		// Rx; borrowed outgoing frame
  ZmFn<void(bool)> consumed;		// GTK; record spans mirror boundary
  ZmFn<void(unsigned)> refreshed;		// GTK; records pending after quantum
  ZmFn<void()> drained;			// GTK
  ZmFn<void()> closing;			// GTK
  ZmFn<void()> closed;			// GTK; real window destruction
};

// Loadable dashboard test module interface.
class Module : public ZmPolymorph {
public:
  virtual int run(ModuleSession &) = 0;
};

using FactoryFn = Module *(*)();

} // ZDash

extern "C" {
  using ZdashModuleFn = ZDash::FactoryFn;
}
#define ZdashModuleFnSym "ZdashModule"

#endif
