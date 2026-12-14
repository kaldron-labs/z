//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <zof/ZuBox.hh>
#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZuUnroll.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZtString.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZtcFB.hh>
#include <zof/ZtcDB.hh>
#include <zof/ZtcMsg.hh>
#include <zof/ZGtkValue.hh>
#include "../src/zdash_module.hh"

using namespace ZuTestUtil;

namespace Telemetry {
using TypeList = ZuTypeList<
  Ztc::HeapTelemetry, Ztc::HashTelemetry, Ztc::ThreadTelemetry,
  Ztc::MxTelemetry, Ztc::QueueTelemetry,
  Ztc::HubTelemetry, Ztc::LinkTelemetry, Ztc::DBTableTelemetry,
  Ztc::DBHostTelemetry, Ztc::DBTelemetry, Ztc::AppTelemetry,
  Ztc::AlertTelemetry, Ztc::PoolTelemetry>;

}

using Frame = ZmRef<ZiIOBuf>;
static ZmRef<ZiIOBuf> allocFrame()
{
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, 1024, ZiIOBuf_Align,
    ZuStringT<"ZDash.TestFrame">, (1U << 20)> allocator;
  return allocator.allocBuf();
}
// Several GTK clock-check batches fit in the fixture's 64 KiB ring.
enum { Burst = 256 };

class Driver : public ZDash::Module {
  struct ActionCheck {
    const char *path, *label, *field, *value;
    bool numeric;
  };
  static constexpr ActionCheck ActionChecks[]{
    {"0:4:0", "Open owner", "count", "55", true},
    {"0:6:0:0", "Open multiplexer", "rxCalls", "160", true},
    {"0:6:0", "Open multiplexer", "nLinks", "2", true},
    {"0:5:0", "Open multiplexer", "idle", "5", true},
    {"0:3:0", "Related queues and engines", "state", "Running", false}
  };
  enum {
    QueueAction = 15, LinkAction, EngineAction, PoolAction, MxAction, ActionEnd
  };
  enum { FullLeafRows = 24 };
  ZuAssert(ActionEnd - QueueAction == sizeof(ActionChecks) / sizeof(*ActionChecks));

public:
  int run(ZDash::ModuleSession &session) override {
    ZuTestMain();
    ZiLog::init("zdash-test");
    ZiLog::level(Ze::Warning);
    auto logPath = ::getenv("ZDASH_TEST_LOG");
    ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path(logPath ? logPath : "&2")));
    ZiLog::start();
    ZuGuard stop{[]() { ZiLog::stop(); }};
    m_local = !session.online;
    m_mapped = ::getenv("ZDASH_TEST_MAPPED");
    m_live = ::getenv("ZDASH_TEST_LIVE");
    m_liveDevice = ::getenv("ZDASH_TEST_DEVICE");
    m_livePublisher = ::getenv("ZDASH_TEST_PUBLISHER");

    ZtString<ZtStringSecret<true,
      ZtStringHeapID<"ZDash.TestToken">>> token{
      ::getenv("ZDASH_TEST_TOKEN")};
    session.token = token;
    session.hidden = !m_mapped;
    session.offline = m_local;
    session.timeout = 15;
    if (auto value = ::getenv("ZDASH_TEST_TIMEOUT")) {
      auto n = ZuBox<unsigned>{value};
      if (!n || n > 3600) return 1;
      session.timeout = n;
    }
    if (!m_local && !token) return 1;
    session.requested = {this, [](Driver *self, ZuBSpan frame) {
      auto msg = Ztc::msg(frame);
      auto request = msg && Ztc::msgBody(msg).tag() == Ztc::Body::Request ?
	    Ztc::msgBody(msg).get<Ztc::Body::Request>() : Zfb::View<Ztc::Request>{};
      if (!request) { self->m_failed = true; return; }
      if (request.get<Ztc::ZfField(Request, alertDate)>() ||
	  request.get<Ztc::ZfField(Request, alertSeqNo)>()) {
	self->m_failed = true;
	return;
      }
      if (!request.get<Ztc::ZfField(Request, subscribe)>()) ++self->m_cancels;
      else if (request.get<Ztc::ZfField(Request, group)>() == Ztc::Group::App)
	++self->m_inventoryReqs;
      else ++self->m_detailReqs;
    }};
    session.ready = {this, [](Driver *self, const ZDash::ModuleHost &host) {
      self->m_host = host;
      self->m_gtkThread = g_thread_self();
      g_signal_connect(host.action_(), "notify::label", G_CALLBACK(+[](
	  GtkButton *, GParamSpec *, gpointer p) {
	++static_cast<Driver *>(p)->m_actionLabels;
      }), self);
      g_signal_connect_after(host.action_(), "draw", G_CALLBACK(+[](
	  GtkWidget *, cairo_t *, gpointer p) -> gboolean {
	auto self = static_cast<Driver *>(p);
	if (auto phase = self->m_actionPhase) {
	  self->m_actionPhase = 0;
	  const auto &check = ActionChecks[phase - QueueAction];
	  if (self->actionPosition_(check.label, true))
	    self->m_host.rxRun([self, phase]() { self->feed_(phase); });
	  else {
	    self->m_failed = true;
	    self->m_host.stop();
	  }
	}
	return false;
      }), self);
      g_signal_connect(host.browser, "draw",
	G_CALLBACK(+[](GtkWidget *, cairo_t *, gpointer p) -> gboolean {
	  auto driver = static_cast<Driver *>(p);
	  if (g_thread_self() != driver->m_gtkThread) driver->m_failed = true;
	  if (driver->m_host.pending_()) ++driver->m_pendingEvents;
	  if (driver->m_checked >= 2 && !driver->m_painted) {
	    driver->m_painted = true;
	    driver->wake_();
	  }
	  if (driver->m_phase == 14 && driver->m_longBatch == 15) driver->wake_();
	  return false;
	}), self);
      for (auto name: {"row-inserted", "row-changed", "row-has-child-toggled"})
	g_signal_connect(host.model, name,
	  G_CALLBACK(+[](GtkTreeModel *, GtkTreePath *, GtkTreeIter *,
	      gpointer p) {
	    auto driver = static_cast<Driver *>(p);
	    if (g_thread_self() != driver->m_gtkThread) driver->m_failed = true;
	    ++driver->m_notifications;
	  }), self);
      g_signal_connect(host.model, "row-deleted",
	G_CALLBACK(+[](GtkTreeModel *, GtkTreePath *, gpointer p) {
	  auto driver = static_cast<Driver *>(p);
	  if (g_thread_self() != driver->m_gtkThread) driver->m_failed = true;
	  ++driver->m_notifications;
	}), self);
      if (self->m_local) self->m_host.rxRun([self]() { self->feed_(1); });
    }};
    session.consumed = {this, [](Driver *self, bool wrapped) {
      self->m_wrapped |= wrapped;
      if (self->m_shutdownPending && !self->m_complete && self->m_host.pending_() > 1) {
	self->m_complete = true;
	gtk_window_close(self->m_host.window);
      }
    }};
    session.drained = {this, [](Driver *self) { self->wake_(); }};
    session.refreshed = {this, [](Driver *self, unsigned pending) {
      if (pending) { ++self->m_partialDrains; self->wake_(); }
    }};
    session.closing = {this, [](Driver *self) {
      self->m_closing = true;
      if (self->m_savedHeap) {
	gtk_tree_row_reference_free(self->m_savedHeap);
	self->m_savedHeap = nullptr;
      }
      if (self->m_event) { g_source_remove(self->m_event); self->m_event = 0; }
    }};
    session.closed = {this, [](Driver *self) { self->m_closed = true; }};
    bool ok = session.session(session);
    ok = ok && !m_failed && m_complete && m_closed &&
      (!m_local || (m_partialDrains && m_pendingEvents &&
	(!m_mapped || m_painted)));
    if (m_local)
      log("partial GTK drains=", m_partialDrains,
	" GTK events with queued telemetry=", m_pendingEvents,
	" populated GTK draw=", m_painted);
    ZuCHECK(ok, "hidden GTK session, telemetry ownership and close event");
    return ok ? 0 : 1;
  }

private:
  bool checkLive_() {
    auto src = m_host.source_(m_liveDevice, m_livePublisher);
    if (m_livePhase == 4) {
      if (src.identity || src.count ||
          gtk_tree_model_iter_n_children(
            gtk_tree_view_get_model(m_host.details), nullptr)) return false;
      std::cout << "# dashboard publisher shutdown\n" << std::flush;
      return true;
    }
    if (!src.identity) return false;
    struct Rows {
      int root;
      GtkTreeIter base;
      bool baseFound = false;
      bool lateFound = false;
      int rag = Ztc::RAG::Off;
      unsigned groups = 0;
      unsigned otherGroups = 0;
      bool mx = false;
      bool link = false;
      unsigned dbLeaves = 0;
      GtkTreeIter tcpQueue{};
      GtkTreeIter tcpLink{};
      GtkTreeIter tcpMx{};
      bool queueFound = false;
      bool linkFound = false;
    } rows{src.row};
    gtk_tree_model_foreach(m_host.model, [](
	GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter,
	gpointer p) -> gboolean {
      auto rows = static_cast<Rows *>(p);
      auto depth = gtk_tree_path_get_depth(path);
      auto indices = gtk_tree_path_get_indices(path);
      ZGtk::Value text;
      gtk_tree_model_get_value(model, iter, 1, &text);
      ZuCSpan key{text.get_string()};
      if (depth == 2) {
	static const char *names[] = {"heaps", "hashTbls", "threads",
	  "multiplexers", "queues", "pools", "engines", "databases"};
	auto &groups = indices[0] == rows->root ? rows->groups : rows->otherGroups;
	for (unsigned i = 0; i < 8; ++i)
	  if (key == names[i]) groups |= 1U << i;
	return false;
      }
      if (indices[0] != rows->root) return false;
      if (depth == 3 && indices[1] == 3 && key == "fixture-mx") {
	rows->mx = !gtk_tree_model_iter_has_child(model, iter);
	rows->tcpMx = *iter;
      }
      if (depth == 3 && indices[1] == 4 && key == "fixture-hub") {
	ZGtk::Value protocol;
	gtk_tree_model_get_value(model, iter, 5, &protocol);
	if (ZuCSpan{protocol.get_string()} == "TCP") {
	  rows->tcpQueue = *iter;
	  rows->queueFound = true;
	}
      }
      if (depth == 4) {
	if (indices[1] == 0) {
	  GtkTreeIter parent;
	  gtk_tree_model_iter_parent(model, &parent, iter);
	  ZGtk::Value name;
	  gtk_tree_model_get_value(model, &parent, 1, &name);
	  ZuCSpan id{name.get_string()};
	  if (id == "ZDash.LiveHeap") rows->lateFound = true;
	  else if (id == "ZDash.BaseHeap") {
	    rows->baseFound = true;
	    rows->base = *iter;
	    ZGtk::Value rag;
	    gtk_tree_model_get_value(model, iter, 0, &rag);
	    rows->rag = rag.get_int();
	  }
	  return false;
	}
	if (indices[1] == 6 && key == "fixture-hub") {
	  rows->link = true;
	  ZGtk::Value id;
	  gtk_tree_model_get_value(model, iter, 2, &id);
	  if (ZuCSpan{id.get_string()} == "link") {
	    ZGtk::Value protocol;
	    gtk_tree_model_get_value(model, iter, 3, &protocol);
	    if (ZuCSpan{protocol.get_string()} == "TCP") {
	      rows->tcpLink = *iter;
	      rows->linkFound = true;
	    }
	  }
	}
	return false;
      }
      if (depth == 5 && indices[1] == 7 &&
	  (key == "fixture-db" || key == "fixture-db2")) ++rows->dbLeaves;
      return false;
    }, &rows);
    if (!rows.baseFound || rows.groups != 255 || !rows.mx || !rows.link ||
	!rows.queueFound || !rows.linkFound || rows.dbLeaves != 4) return false;
    switch (m_livePhase) {
      case 0: {
	if (rows.rag != Ztc::RAG::Green || rows.lateFound) return false;
	if (!checkRequests_(7, 0)) return false;
	m_liveGeneration = src.generation;
	m_row = src.identity;
	m_heap = rows.base;
	if (!m_host.select_(m_heap)) return false;
	std::cout << "# dashboard initial\n" << std::flush;
      } break;
      case 1: {
	if (!rows.lateFound || rows.rag != Ztc::RAG::Red) return false;
	if (!checkRequests_(7, 0)) return false;
	if (!m_host.select_(rows.tcpQueue) || !checkDetail_("level", "90.00%", true) ||
	    !checkDetail_("rag", "Red", false) || src.rag != Ztc::RAG::Green) return false;
	gtk_button_clicked(m_host.action_());
	if (!selected_(rows.tcpLink) || !checkDetail_("rxCalls", "140", true)) return false;
	gtk_button_clicked(m_host.action_());
	if (!selected_(rows.tcpMx) || !m_host.select_(m_heap)) {
	  m_failed = true;
	  m_host.stop();
	  return false;
	}
	auto oldPath = gtk_tree_model_get_path(m_host.model, &m_heap);
	auto path = gtk_tree_model_get_path(m_host.model, &rows.base);
	bool same = !gtk_tree_path_compare(oldPath, path);
	gtk_tree_path_free(oldPath);
	gtk_tree_path_free(path);
	if (src.generation != m_liveGeneration || !same) {
	  m_failed = true;
	  m_host.stop();
	  return false;
	}
	std::cout << "# dashboard live update\n" << std::flush;
      } break;
      case 2:
	if (src.count < 2 || rows.otherGroups != 255) return false;
	if (m_detailReqs < 14) return false;
	if (!checkRequests_(14, 0)) return false;
	if (!m_host.select_(rows.tcpQueue)) return false;
	gtk_button_clicked(m_host.action_());
	if (!selected_(rows.tcpLink) || !m_host.select_(m_heap)) {
	  m_failed = true;
	  m_host.stop();
	  return false;
	}
	std::cout << "# dashboard late publisher\n" << std::flush;
	break;
      case 3:
	if (src.generation <= m_liveGeneration || !rows.lateFound ||
	    rows.rag != Ztc::RAG::Red) return false;
	if (src.count < 2 || rows.otherGroups != 255 || m_detailReqs < 28) return false;
	if (!checkRequests_(28, 0)) return false;
	GtkTreeIter parent;
	bool stable = src.identity == m_row && selected_(m_heap) &&
	  gtk_tree_model_iter_parent(m_host.model, &parent, &m_heap) &&
	  m_host.expanded_(parent) &&
	  checkDetail_("id", "ZDash.BaseHeap", false) &&
	  checkDetail_("rag", "Red", false);
	if (!stable) { m_failed = true; m_host.stop(); return false; }
	std::cout << "# dashboard transport reconnection\n" << std::flush;
	break;
    }
    ++m_livePhase;
    return false;
  }

  bool checkRequests_(unsigned details, unsigned cancels) {
    if (m_inventoryReqs == 1 && m_detailReqs == details &&
	m_cancels == cancels) return true;
    log("unexpected dashboard requests: inventory=", m_inventoryReqs.load_(),
	" detail=", m_detailReqs.load_(), " cancel=", m_cancels.load_());
    m_failed = true;
    m_host.stop();
    return false;
  }

  static uint64_t formatAllocs_() {
    uint64_t n = 0;
    Ztc::HeapMgr::all([&n](Ztc::Heap *heap) {
      if (heap->telKey().p<0>() != "ZDash.Value") return;
      Ztc::HeapTelemetry data;
      heap->telemetry(data);
      n += data.cacheAllocs + data.heapAllocs;
    });
    return n;
  }

  void expandAll_() {
    gtk_tree_model_foreach(m_host.model, [](
	GtkTreeModel *model, GtkTreePath *, GtkTreeIter *iter, gpointer p) -> gboolean {
      if (gtk_tree_model_iter_has_child(model, iter))
	static_cast<Driver *>(p)->m_host.expand_(*iter, true);
      return false;
    }, this);
  }

  bool selected_(GtkTreeIter iter) {
    auto tree = m_host.table_(iter);
    if (!tree) return false;
    GtkTreeIter selected;
    auto model = gtk_tree_view_get_model(tree);
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(tree), nullptr, &selected))
      return false;
    void *key = nullptr;
    gtk_tree_model_get(model, &selected, 0, &key, -1);
    return m_host.identity_(iter) == key;
  }

  bool selectAction_(unsigned phase) {
    GtkTreeIter iter;
    return gtk_tree_model_get_iter_from_string(
	m_host.model, &iter, ActionChecks[phase - QueueAction].path) &&
      m_host.select_(iter);
  }

  bool actionPosition_(ZuCSpan label, bool capture) {
    auto action = GTK_WIDGET(m_host.action_());
    int x = 0, y = 0;
    if (!capture) gtk_container_check_resize(GTK_CONTAINER(m_host.window));
    if (!gtk_widget_get_mapped(action) ||
	ZuCSpan{gtk_button_get_label(GTK_BUTTON(action))} != label ||
	!gtk_widget_translate_coordinates(action, GTK_WIDGET(m_host.window), 0, 0, &x, &y))
      return false;
    auto width = gtk_widget_get_allocated_width(action);
    if (capture) {
      m_actionX = x;
      m_actionWidth = width;
      m_actionLabelsBefore = m_actionLabels;
      return true;
    }
    bool stable = m_actionX == x && m_actionWidth == width &&
      m_actionLabels == m_actionLabelsBefore;
    if (!stable) log("Action geometry during telemetry refresh: x ", m_actionX, " → ", x,
	", width ", m_actionWidth, " → ", width, ", label changes ",
	m_actionLabelsBefore, " → ", m_actionLabels);
    return stable;
  }

  static bool press_(GtkWidget *widget, guint key) {
    if (!widget) return false;
    GdkEventKey event{};
    event.type = GDK_KEY_PRESS;
    event.keyval = key;
    gboolean handled = false;
    g_signal_emit_by_name(widget, "key-press-event", &event, &handled);
    return handled;
  }

  static bool cell_(GtkTreeView *view, unsigned column, int row, ZuCSpan expected) {
    if (!view) return false;
    auto col = gtk_tree_view_get_column(view, column);
    auto model = gtk_tree_view_get_model(view);
    GtkTreeIter iter;
    if (!col || !gtk_tree_model_iter_nth_child(model, &iter, nullptr, row)) return false;
    gtk_tree_view_column_cell_set_cell_data(col, model, &iter, false, false);
    auto cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(col));
    char *text = nullptr;
    if (cells) g_object_get(g_list_last(cells)->data, "text", &text, nullptr);
    bool ok = ZuCSpan{text} == expected;
    g_free(text);
    g_list_free(cells);
    return ok;
  }

  bool clickExpander_(GtkTreeIter row, GdkPoint *point = nullptr) {
    auto view = m_host.table_(row);
    if (!view) return false;
    gtk_container_check_resize(GTK_CONTAINER(m_host.window));
    auto model = gtk_tree_view_get_model(view);
    GtkTreeIter iter;
    auto key = m_host.identity_(row);
    if (!gtk_tree_model_get_iter_first(model, &iter)) return false;
    do {
      void *candidate = nullptr;
      gtk_tree_model_get(model, &iter, 0, &candidate, -1);
      if (candidate == key) break;
    } while (gtk_tree_model_iter_next(model, &iter));
    if (!gtk_list_store_iter_is_valid(GTK_LIST_STORE(model), &iter)) return false;
    auto col = gtk_tree_view_get_column(view, 0);
    gtk_tree_view_column_cell_set_cell_data(col, model, &iter, false, false);
    auto cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(col));
    int start = 0, width = 0;
    bool found = cells && cells->next && gtk_tree_view_column_cell_get_position(
      col, GTK_CELL_RENDERER(cells->data), &start, &width);
    g_list_free(cells);
    if (!found || width <= 0) return false;
    auto path = gtk_tree_model_get_path(model, &iter);
    GdkRectangle area{};
    gtk_tree_view_get_cell_area(view, path, col, &area);
    gtk_tree_path_free(path);
    int x = area.x + start + width / 2;
    int y = area.y + area.height / 2;
    if (point) {
      int widgetX, widgetY;
      gtk_tree_view_convert_bin_window_to_widget_coords(view, x, y, &widgetX, &widgetY);
      if (!gtk_widget_translate_coordinates(GTK_WIDGET(view), GTK_WIDGET(m_host.browser),
	  widgetX, widgetY, &point->x, &point->y)) return false;
    }
    return clickTable_(view, x, y);
  }

  static bool clickTable_(GtkTreeView *view, int x, int y, GdkEventType type = GDK_BUTTON_PRESS) {
    GdkEventButton event{};
    event.type = type;
    event.window = gtk_tree_view_get_bin_window(view);
    event.button = GDK_BUTTON_PRIMARY;
    event.x = x;
    event.y = y;
    gboolean handled = false;
    g_signal_emit_by_name(view, "button-press-event", &event, &handled);
    return handled;
  }

  bool checkScrolledHeapDisclosure_(GtkTreeView *view, GtkTreeIter heaps, GtkTreePath *first,
      GtkScrolledWindow *scroll, GtkTreeViewColumn *sort) {
    auto model = gtk_tree_view_get_model(view);
    GtkTreeIter cell;
    if (!gtk_tree_model_iter_nth_child(model, &cell, nullptr,
	gtk_tree_path_get_indices(first)[0] + 2)) return false;
    void *key = nullptr;
    gtk_tree_model_get(model, &cell, 0, &key, -1);
    GtkTreeIter heap;
    if (!gtk_tree_model_iter_children(m_host.model, &heap, &heaps)) return false;
    while (m_host.identity_(heap) != key)
      if (!gtk_tree_model_iter_next(m_host.model, &heap)) return false;
    GdkPoint point{};
    if (!clickExpander_(heap, &point) || !m_host.expanded_(heap)) return false;
    gtk_container_check_resize(GTK_CONTAINER(m_host.window));
    view = m_host.table_(heap);
    if (!view) return false;
    int x, y;
    if (!gtk_widget_translate_coordinates(GTK_WIDGET(m_host.browser), GTK_WIDGET(view),
	point.x, point.y, &x, &y)) return false;
    gtk_tree_view_convert_widget_to_bin_window_coords(view, x, y, &x, &y);
    if (!clickTable_(view, x, y) || m_host.expanded_(heap)) return false;
    if (!clickTable_(view, x, y, GDK_2BUTTON_PRESS) || m_host.expanded_(heap))
      return false;
    return checkSortedHeapDisclosure_(heap, scroll, sort);
  }

  bool checkSortedHeapDisclosure_(GtkTreeIter heap, GtkScrolledWindow *scroll,
      GtkTreeViewColumn *sort) {
    if (!clickExpander_(heap) || !m_host.expanded_(heap)) return false;
    auto adjust = gtk_scrolled_window_get_vadjustment(scroll);
    auto before = gtk_adjustment_get_value(adjust);
    gtk_tree_view_column_clicked(sort);
    gtk_container_check_resize(GTK_CONTAINER(m_host.window));
    auto clip = gtk_bin_get_child(GTK_BIN(scroll));
    GtkTreeIter child;
    auto summary = m_host.table_(heap);
    auto arena = gtk_tree_model_iter_children(m_host.model, &child, &heap) ?
      m_host.table_(child) : nullptr;
    bool ok = summary && arena && m_host.expanded_(heap) && selected_(m_heap) &&
      gtk_tree_view_column_get_sort_order(sort) == GTK_SORT_DESCENDING &&
      gtk_adjustment_get_value(adjust) == before;
    if (!ok) log("Heap sort state: summary=", bool(summary), " arena=", bool(arena),
      " expanded=", m_host.expanded_(heap), " selected=", selected_(m_heap),
      " scroll=", gtk_adjustment_get_value(adjust), " expected=", before);
    if (ok) {
      auto model = gtk_tree_view_get_model(summary);
      auto index = gtk_tree_model_iter_n_children(model, nullptr) - 1;
      GtkTreeIter cell;
      void *key = nullptr;
      if (gtk_tree_model_iter_nth_child(model, &cell, nullptr, index))
	gtk_tree_model_get(model, &cell, 0, &key, -1);
      auto path = gtk_tree_path_new_from_indices(index, -1);
      GdkRectangle area{};
      gtk_tree_view_get_background_area(summary, path, nullptr, &area);
      gtk_tree_path_free(path);
      int x, heapY = 0, arenaY = 0;
      gtk_tree_view_convert_bin_window_to_widget_coords(summary, 0, area.y, &x, &heapY);
      ok = key == m_host.identity_(heap) &&
	gtk_widget_translate_coordinates(GTK_WIDGET(summary), clip, x, heapY, &x, &heapY) &&
	gtk_widget_translate_coordinates(GTK_WIDGET(arena), clip, 0, 0, &x, &arenaY) &&
	heapY >= gtk_adjustment_get_page_size(adjust) && arenaY == heapY + area.height;
      if (!ok) log("Sorted heap geometry: identity=", key == m_host.identity_(heap),
	" heap=", heapY, " height=", area.height, " arena=", arenaY,
	" page=", gtk_adjustment_get_page_size(adjust));
      if (ok) {
	gtk_adjustment_set_value(adjust, before + heapY - area.height);
	ok = clickExpander_(heap) && !m_host.expanded_(heap);
      }
    }
    gtk_tree_view_column_clicked(sort);
    gtk_container_check_resize(GTK_CONTAINER(m_host.window));
    gtk_adjustment_set_value(adjust, before);
    if (!ok) log("Expanded heap sort, scroll position or arena adjacency");
    return ok;
  }

  bool findLeaf_(GtkTreeIter list, ZuCSpan name, GtkTreeIter &parent) {
    if (!gtk_tree_model_iter_children(m_host.model, &parent, &list)) return false;
    do {
      ZGtk::Value id;
      gtk_tree_model_get_value(m_host.model, &parent, 1, &id);
      if (ZuCSpan{id.get_string()} == name) return true;
    } while (gtk_tree_model_iter_next(m_host.model, &parent));
    log("Missing leaf table ", name);
    return false;
  }

  bool checkFullLeafTable_(GtkTreeIter parent) {
    GtkTreeIter first;
    auto view = gtk_tree_model_iter_children(m_host.model, &first, &parent) ?
      m_host.table_(first) : nullptr;
    bool ok = false;
    if (view) {
      auto scroll = GTK_SCROLLED_WINDOW(gtk_widget_get_parent(GTK_WIDGET(view)));
      GtkPolicyType horizontal, vertical;
      gtk_scrolled_window_get_policy(scroll, &horizontal, &vertical);
      auto n = gtk_tree_model_iter_n_children(gtk_tree_view_get_model(view), nullptr);
      if (n) {
	auto last = gtk_tree_path_new_from_indices(n - 1, -1);
	GdkRectangle row{};
	gtk_tree_view_get_background_area(view, last, nullptr, &row);
	int y;
	gtk_tree_view_convert_bin_window_to_widget_coords(view, 0, row.y, nullptr, &y);
	auto height = gtk_widget_get_allocated_height(GTK_WIDGET(view));
	ok = horizontal == GTK_POLICY_NEVER && vertical == GTK_POLICY_NEVER &&
	  n == FullLeafRows && row.height > 0 && y + row.height <= height;
	if (!ok) log("Leaf rows=", n, " last row ends at ", y + row.height, " height=", height,
	  " scroll policies=", int(horizontal), "/", int(vertical));
	gtk_tree_path_free(last);
      }
    } else log("Expanded leaf table has no view");
    return ok;
  }

  static bool foreground_(PangoAttrList *attrs, unsigned index,
      uint16_t red, uint16_t green, uint16_t blue) {
    if (!attrs) return false;
    auto iter = pango_attr_list_get_iterator(attrs);
    bool ok = false;
    do {
      int start = 0, end = 0;
      pango_attr_iterator_range(iter, &start, &end);
      if (index < unsigned(start) || index >= unsigned(end)) continue;
      auto attribute = reinterpret_cast<PangoAttrColor *>(
	pango_attr_iterator_get(iter, PANGO_ATTR_FOREGROUND));
      ok = attribute && attribute->color.red == red &&
	attribute->color.green == green && attribute->color.blue == blue;
      break;
    } while (pango_attr_iterator_next(iter));
    pango_attr_iterator_destroy(iter);
    return ok;
  }

  struct RGB { uint8_t red, green, blue; };
  bool checkAccent_(GtkTreeIter category, RGB light, RGB dark) {
    auto header = m_host.header_(category);
    if (!header) return false;
    auto label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(header)));
    auto attrs = pango_layout_get_attributes(gtk_label_get_layout(label));
    constexpr unsigned title = sizeof("▾  ") - 1;
    auto matches = [attrs](RGB color) {
      return foreground_(attrs, title, uint16_t(color.red * 257),
	uint16_t(color.green * 257), uint16_t(color.blue * 257));
    };
    return matches(light) || matches(dark);
  }

  bool checkPalette_(GtkTreeView *view) {
    auto scroll = gtk_bin_get_child(GTK_BIN(m_host.browser));
    auto viewport = gtk_bin_get_child(GTK_BIN(scroll));
    auto rows = gtk_bin_get_child(GTK_BIN(viewport));
    auto context = gtk_widget_get_style_context(rows);
    auto provider = gtk_css_provider_new();
    gtk_style_context_add_provider(context, GTK_STYLE_PROVIDER(provider),
      GTK_STYLE_PROVIDER_PRIORITY_USER);
    auto model = gtk_tree_view_get_model(view);
    auto col = gtk_tree_view_get_column(view, 0);
    auto selection = gtk_tree_view_get_selection(view);
    GtkTreeIter saved;
    bool restore = gtk_tree_selection_get_selected(selection, nullptr, &saved);
    GtkTreeIter red;
    bool ok = gtk_tree_model_iter_nth_child(model, &red, nullptr, 0);
    static const char *styles[]{
      "* { color: #000000; background-color: #ffffff; }",
      "* { color: #ffffff; background-color: #000000; }",
      "* { color: #202020; background-color: #202020; }"
    };
    for (unsigned i = 0; ok && i < 3; ++i) {
      gtk_css_provider_load_from_data(provider, styles[i], -1, nullptr);
      g_signal_emit_by_name(rows, "style-updated");
      for (bool highlighted : {false, true}) {
	if (highlighted) gtk_tree_selection_select_iter(selection, &red);
	else gtk_tree_selection_unselect_all(selection);
	gtk_tree_view_column_cell_set_cell_data(col, model, &red, false, false);
	auto cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(col));
	PangoAttrList *attrs = nullptr;
	if (cells) g_object_get(cells->data, "attributes", &attrs, nullptr);
	g_list_free(cells);
	if (!attrs) { ok = false; break; }
	bool bright = (i == 1) != highlighted;
	ok &= bright ? foreground_(attrs, 0, 0xffff, 0x1010, 0x1010) :
	  foreground_(attrs, 0, 0x9090, 0, 0);
	ok &= bright ? foreground_(attrs, 5, 0x5e5e, 0xe1e1, 0xc2c2) :
	  foreground_(attrs, 5, 0, 0x7070, 0x6464);
	pango_attr_list_unref(attrs);
      }
      static const uint16_t headingColors[]{0, 0xffff, 0x2020};
      auto label = GTK_LABEL(gtk_tree_view_column_get_widget(col));
      auto shade = headingColors[i];
      ok &= foreground_(gtk_label_get_attributes(label), 0, shade, shade, shade);
      auto detailCol = gtk_tree_view_get_column(m_host.details, 0);
      auto detailHeading = GTK_LABEL(gtk_tree_view_column_get_widget(detailCol));
      ok &= foreground_(gtk_label_get_attributes(detailHeading), 0, shade, shade, shade);
    }
    if (restore) gtk_tree_selection_select_iter(selection, &saved);
    else gtk_tree_selection_unselect_all(selection);
    gtk_style_context_remove_provider(context, GTK_STYLE_PROVIDER(provider));
    g_signal_emit_by_name(rows, "style-updated");
    g_object_unref(provider);
    if (!ok) log("Heading, status mark or selected-row accent used the wrong palette");
    return ok;
  }

  static bool checkOwnerPalette_(GtkTreeView *view) {
    auto selection = gtk_tree_view_get_selection(view);
    GtkTreeModel *model = nullptr;
    GtkTreeIter row;
    if (!gtk_tree_selection_get_selected(selection, &model, &row)) return false;
    auto col = gtk_tree_view_get_column(view, 1);
    auto cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(col));
    unsigned colors[2]{};
    for (unsigned i = 0; i < 2; ++i) {
      if (!i) gtk_tree_selection_unselect_iter(selection, &row);
      else gtk_tree_selection_select_iter(selection, &row);
      gtk_tree_view_column_cell_set_cell_data(col, model, &row, false, false);
      PangoAttrList *attrs = nullptr;
      if (cells) g_object_get(cells->data, "attributes", &attrs, nullptr);
      if (!attrs) continue;
      if (foreground_(attrs, 0, 0x2020, 0x8080, 0x8080)) colors[i] = 1;
      else if (foreground_(attrs, 0, 0x4040, 0xffff, 0xffff)) colors[i] = 2;
      pango_attr_list_unref(attrs);
    }
    g_list_free(cells);
    return colors[0] + colors[1] == 3;
  }

  bool checkFormatting_() {
    auto read = [this]() {
      gtk_tree_model_foreach(m_host.model, [](
	  GtkTreeModel *model, GtkTreePath *, GtkTreeIter *iter,
	  gpointer p) -> gboolean {
	for (int col = 1; col < gtk_tree_model_get_n_columns(model); ++col) {
	  ZGtk::Value value;
	  gtk_tree_model_get_value(model, iter, col, &value);
	}
	return false;
      }, this);
    };
    read(); // Warm up the largest key and its named formatting arena.
    auto before = formatAllocs_();
    for (unsigned i = 0; i < 4; ++i) read();
    bool ok = before && formatAllocs_() == before;
    if (!ok) log("model formatting did not reuse its named heap buffer");
    return ok;
  }

  template <typename T>
  static T sample() {
    T data;
    if constexpr (ZuIsSame<T, Ztc::HeapTelemetry>{}) {
      data.id = "heap";
      data.partition = 7;
      data.vshift = 4;
      data.size = 128;
      data.alignment = 64;
      data.sharded = true;
    } else if constexpr (ZuIsSame<T, Ztc::HashTelemetry>{}) {
      data.id = "hash";
      data.addr = 0x1234;
    } else if constexpr (ZuIsSame<T, Ztc::ThreadTelemetry>{}) {
      data.tid = 1234567;
      data.name = "alpha";
      data.cpuUsage = 0.1001;
      data.partition = UINT16_MAX;
      data.sid = ZuCmp<uint16_t>::null();
      data.sysPriority = ZuCmp<int32_t>::null();
    } else if constexpr (ZuIsSame<T, Ztc::MxTelemetry>{}) {
      data.id = "mx";
    } else if constexpr (ZuIsSame<T, Ztc::QueueTelemetry>{}) {
      data.ownerID = "owner";
      data.id = "queue";
      data.type = Ztc::QueueType::Tx;
      data.occupancyUnit = data.capacityUnit = data.departureUnit = Ztc::QueueUnit::Packets;
      data.fullMeasured = true;
      data.ownerKind = Ztc::QueueOwnerKind::Link;
      data.ownerProtocol = Ztc::LinkType::QUIC;
      data.ownerEngineID = "hub";
      data.ownerObjectID = "child";
      data.size = 100;
      data.count = 50;
    } else if constexpr (ZuIsSame<T, Ztc::HubTelemetry>{}) {
      data.id = "hub";
      data.linkType = Ztc::LinkType::QUIC;
      data.mxID = "mx";
    } else if constexpr (ZuIsSame<T, Ztc::LinkTelemetry>{} ||
	ZuIsSame<T, Ztc::PoolTelemetry>{}) {
      data.hubID = "hub";
      data.id = "child";
      data.type = Ztc::LinkType::QUIC;
      if constexpr (ZuIsSame<T, Ztc::LinkTelemetry>{}) data.trafficMeasured = true;
    } else if constexpr (ZuIsSame<T, Ztc::DBTableTelemetry>{} ||
	ZuIsSame<T, Ztc::DBHostTelemetry>{}) {
      data.dbID = "db";
      data.id = "child";
    } else if constexpr (ZuIsSame<T, Ztc::DBTelemetry>{}) {
      data.self = "db";
      data.state = Ztc::DBHostState::Active;
    }
    return data;
  }

  bool checkDetail_(ZuCSpan field, ZuCSpan expected, bool numeric) {
    auto model = gtk_tree_view_get_model(m_host.details);
    GtkTreeIter iter;
    if (!gtk_tree_model_get_iter_first(model, &iter)) return false;
    do {
      ZGtk::Value key;
      gtk_tree_model_get_value(model, &iter, 0, &key);
      if (ZuCSpan{key.get_string()} != field) continue;
      ZGtk::Value value, align;
      gtk_tree_model_get_value(model, &iter, 1, &value);
      bool ok = ZuCSpan{value.get_string()} == expected;
      if (!ok) log("detail ", field, " expected ", expected, " got ", value.get_string());
      if (field == "rag" && iter.stamp != gtk_tree_model_iter_n_children(model, nullptr)) {
	log("rag is not the final detail field");
	ok = false;
      }
      gtk_tree_model_get_value(model, &iter, 2, &align);
      ok &= align.get_float() == (numeric ? 1 : 0);
      auto col = gtk_tree_view_get_column(m_host.details, 1);
      gtk_tree_view_column_cell_set_cell_data(col, model, &iter, false, false);
      auto cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(col));
      gboolean bg = false;
      gfloat xalign = -1;
      gchar *text = nullptr;
      g_object_get(cells->data, "background-set", &bg, "xalign", &xalign,
	"text", &text, nullptr);
      ok &= bool(bg) == !(iter.stamp & 1) && xalign == (numeric ? 1 : 0) &&
	ZuCSpan{text} == expected;
      if (!ok) log("detail ", field, " renderer text=", text, " align=", xalign,
	" stripe=", bg, " row=", iter.stamp - 1);
      g_free(text);
      g_list_free(cells);
      if (!ok) log("detail field ", field, " value, alignment or stripe differs");
      return ok;
    } while (gtk_tree_model_iter_next(model, &iter));
    log("detail field ", field, " not found");
    return false;
  }

  bool checkDetailOrder_(ZuSpan<const ZuCSpan> fields) {
    auto model = gtk_tree_view_get_model(m_host.details);
    for (unsigned i = 0; i < fields.length(); ++i) {
      GtkTreeIter iter;
      if (!gtk_tree_model_iter_nth_child(model, &iter, nullptr, i)) return false;
      ZGtk::Value key;
      gtk_tree_model_get_value(model, &iter, 0, &key);
      if (ZuCSpan{key.get_string()} != fields[i]) {
	log("detail row ", i, " expected ", fields[i], " got ", key.get_string());
	return false;
      }
    }
    return true;
  }

  bool checkKeys_() {
    auto lookup = [this](const char *path, GtkTreeIter &iter) {
      return gtk_tree_model_get_iter_from_string(m_host.model, &iter, path);
    };
    GtkTreeIter heaps, heap, heapID, threads, thread, logical;
    if (!lookup("0:0", heaps) || !lookup("0:0:0:0", heap) ||
	!lookup("0:2", threads) || !lookup("0:2:0", thread)) {
      log("Missing canonical Threads or Heaps rows");
      return false;
    }
    auto heapHeader = m_host.header_(heaps);
    auto threadHeader = m_host.header_(threads);
    if (!heapHeader || !threadHeader) {
      log("No mapped Threads or Heaps header");
      return false;
    }
    gtk_button_clicked(GTK_BUTTON(heapHeader));
    bool headers = m_host.expanded_(heaps) &&
      press_(threadHeader, GDK_KEY_Right) && m_host.expanded_(threads) &&
      m_host.expanded_(heaps) && m_host.select_(thread);
    auto threadView = m_host.table_(thread);
    headers &= cell_(threadView, 2, 0, "10.01%") &&
      checkDetail_("cpuUsage", "10.01%", true) &&
      checkDetailOrder_({"name", "sid", "tid", "cpuUsage", "cpuset"}) &&
      cell_(threadView, 1, 0, "1234567") && checkDetail_("tid", "1234567", true) &&
      checkDetail_("sid", "", true) && checkDetail_("sysPriority", "", true) &&
      checkDetail_("main", "false", false) &&
      checkDetail_("partition", "", true);
    if (threadView) {
      auto cpu = gtk_tree_view_get_column(threadView, 2);
      gtk_tree_view_column_clicked(cpu);
      headers &= cell_(threadView, 2, 0, "10.01%") &&
	gtk_tree_view_column_get_sort_indicator(cpu) &&
	gtk_tree_view_column_get_sort_order(cpu) == GTK_SORT_ASCENDING &&
	selected_(thread);
      gtk_tree_view_column_clicked(cpu);
      headers &= gtk_tree_view_column_get_sort_order(cpu) == GTK_SORT_DESCENDING &&
	cell_(threadView, 2, 0, "90.00%") && cell_(threadView, 2, 1, "10.01%") &&
	checkPalette_(threadView) && selected_(thread) &&
	press_(GTK_WIDGET(threadView), GDK_KEY_Left) && gtk_widget_has_focus(threadHeader);
    }
    GtkTreeIter zeroPartition;
    headers &= lookup("0:2:1", zeroPartition) && m_host.select_(zeroPartition) &&
      checkDetail_("partition", "0", true) && cell_(threadView, 0, 0, "●  timer") &&
      checkDetail_("sid", "0", true) && checkDetail_("sysPriority", "0", true) &&
      checkDetail_("name", "zumd-946e4847b049:timer", false);
    if (!headers) log("Threads and Heaps disclosure, keyboard and CPU sort");
    gtk_widget_grab_focus(threadHeader);
    headers &= press_(threadHeader, GDK_KEY_Left) && !m_host.expanded_(threads) &&
      m_host.expanded_(heaps);
    headers &= lookup("0:0:0", heapID) && m_host.select_(heapID) &&
      checkDetail_("allocated", "10", true) && checkDetail_("globalPeak", "7", true);
    headers &= lookup("0:1:1", logical) && m_host.select_(logical) &&
      checkDetail_("count", "100", true) && checkDetail_("resizes", "0", true);
    GtkTreeIter hashIndex;
    headers &= lookup("0:1:1:1", hashIndex) &&
      clickExpander_(heapID) && bool(m_host.table_(heap)) &&
      clickExpander_(heapID) && !m_host.table_(heap) &&
      clickExpander_(logical) && bool(m_host.table_(hashIndex)) &&
      clickExpander_(logical) && !m_host.table_(hashIndex);
    if (!headers) log("Heap and hash summaries or disclosure");
    GtkTreeIter queue, link, mx, hosts, tables, table, database;
    if (!lookup("0:4:0", queue) || !lookup("0:6:0:0", link) ||
	!lookup("0:3:0", mx) || !lookup("0:7:0", database) ||
	!lookup("0:7:0:0", hosts) || !lookup("0:7:0:1", tables) ||
	!lookup("0:7:0:1:0", table)) return false;
    bool selectedQueue = m_host.select_(queue);
    bool level = cell_(m_host.table_(queue), 4, 0, "50.00%");
    bool drain = checkDetail_("drainRate", "20.00", true) &&
      checkDetail_("depthUnit", "packets", false) &&
      checkDetail_("capacityUnit", "packets", false) && checkDetail_("drainUnit", "bytes", false);
    if (!selectedQueue || !level || !drain)
      log("Queue: selection=", selectedQueue, " level=", level, " drain=", drain);
    headers &= selectedQueue && level && drain && checkDetailOrder_({
      "ownerID", "id", "type", "inBytes", "outBytes", "inCount", "outCount", "count", "size",
      "full", "depthUnit", "capacityUnit", "drainUnit", "fullMeasured", "ownerKind",
      "ownerProtocol", "ownerEngineID", "ownerObjectID", "occupancyNs", "owner", "level",
      "depthChangeRate", "drainRate", "fullRate", "rag"});
    auto queueView = m_host.table_(queue);
    if (queueView) {
      headers &= gtk_tree_view_get_n_columns(queueView) == 10 &&
	ZuCSpan{gtk_tree_view_column_get_title(gtk_tree_view_get_column(queueView, 6))} ==
	  "Drain/s" &&
	checkOwnerPalette_(queueView);
      auto fullRate = gtk_tree_view_get_column(queueView, 9);
      gtk_tree_view_column_clicked(fullRate);
      gtk_tree_view_column_clicked(fullRate);
      headers &= cell_(queueView, 9, 0, "3.50") && cell_(queueView, 6, 1, "0.00") &&
	cell_(queueView, 4, 2, "") && selected_(queue);
    }
    gtk_button_clicked(m_host.action_());
    bool selectedLink = m_host.selected_() == m_host.identity_(link) && selected_(link);
    bool callRate = checkDetail_("callRate", "20.00", true);
    if (!selectedLink || !callRate) log("Link: selection=", selectedLink, " rate=", callRate);
    headers &= selectedLink && callRate;
    auto links = m_host.table_(link);
    if (links) {
      auto calls = gtk_tree_view_get_column(links, 6);
      auto recent = gtk_tree_view_get_column(links, 8);
      gtk_tree_view_column_clicked(calls);
      gtk_tree_view_column_clicked(calls);
      headers &= cell_(links, 6, 0, "10,000") && selected_(link);
      gtk_tree_view_column_clicked(recent);
      gtk_tree_view_column_clicked(recent);
      headers &= cell_(links, 8, 0, "20.00") &&
	cell_(links, 8, 1, "0.00") && selected_(link);
    }
    gtk_button_clicked(m_host.action_());
    bool selectedMx = m_host.selected_() == m_host.identity_(mx) && selected_(mx);
    if (!selectedMx) log("Multiplexer was not selected after link activation");
    headers &= selectedMx;
    GtkTreeIter unbounded;
    if (!lookup("0:4:2", unbounded) || !m_host.select_(unbounded)) return false;
    gtk_button_clicked(m_host.action_());
    headers &= selected_(unbounded) && checkDetail_("owner", "QUIC hub / missing", false) &&
      checkDetail_("level", "", true) && checkDetail_("drainRate", "", true) &&
      checkDetail_("depthUnit", "buffers", false) && checkDetail_("drainUnit", "", false);
    headers &= m_host.select_(database) && checkDetail_("sizeBytes", "10.00 MiB", true) &&
      checkDetail_("growthRate", "", true) && clickExpander_(database) &&
      m_host.header_(hosts) && m_host.header_(tables);
    if (auto databases = m_host.table_(database)) {
      auto size = gtk_tree_view_get_column(databases, 4);
      gtk_tree_view_column_clicked(size);
      gtk_tree_view_column_clicked(size);
      headers &= cell_(databases, 4, 0, "100.00 MiB") && selected_(database);
    } else headers = false;
    headers &= m_host.select_(table) && checkDetail_("missRate", "5.00", true);
    if (auto dbTables = m_host.table_(table)) {
      auto loads = gtk_tree_view_get_column(dbTables, 2);
      auto misses = gtk_tree_view_get_column(dbTables, 3);
      auto hitRate = gtk_tree_view_get_column(dbTables, 4);
      auto recent = gtk_tree_view_get_column(dbTables, 5);
      gtk_tree_view_column_clicked(loads);
      gtk_tree_view_column_clicked(loads);
      headers &= cell_(dbTables, 2, 0, "1,230") && cell_(dbTables, 2, 1, "0") &&
	cell_(dbTables, 2, 2, "") && selected_(table);
      gtk_tree_view_column_clicked(misses);
      gtk_tree_view_column_clicked(misses);
      headers &= cell_(dbTables, 3, 0, "100") && selected_(table);
      gtk_tree_view_column_clicked(hitRate);
      headers &= cell_(dbTables, 4, 0, "0.00%") && cell_(dbTables, 4, 1, "98.40%") &&
	cell_(dbTables, 4, 2, "");
      gtk_tree_view_column_clicked(hitRate);
      headers &= cell_(dbTables, 4, 0, "98.40%") && cell_(dbTables, 4, 1, "0.00%") &&
	cell_(dbTables, 4, 2, "") && selected_(table);
      gtk_tree_view_column_clicked(recent);
      gtk_tree_view_column_clicked(recent);
      headers &= cell_(dbTables, 5, 0, "5.00") && selected_(table);
    } else headers = false;
    headers &= m_host.expanded_(tables) &&
      m_host.expanded_(heaps) && m_host.expand_(database, false) &&
      !m_host.table_(table) && m_host.expanded_(tables) &&
      m_host.expand_(database, true) && selected_(table) && m_host.select_(heap);
    GtkTreeIter queues, dbCategory;
    headers &= lookup("0:4", queues) && lookup("0:7", dbCategory) &&
      checkAccent_(queues, {0xa0, 0x4c, 0}, {0xff, 0x90, 0}) &&
      checkAccent_(dbCategory, {0x76, 0x64, 0}, {0xff, 0xff, 0});
    if (!headers) log("Database footprint, nested disclosure or category accents");
    // Literal fixture expectations cover all displayed identities and labels.
    // A GTK path followed by the five identity columns.
    static const char *rows[][6] = {
      {"0", "publisher", "test-a", "2", "", ""},
      {"0:0", "heaps", "alignment", "partition", "sharded", ""},
      {"0:0:0", "heap", "", "", "", ""},
      {"0:0:0:0", "128", "64", "7", "1", ""},
      {"0:0:0:1", "128", "64", "8", "1", ""},
      {"0:1", "hashTbls", "addr", "", "", ""},
      {"0:1:0", "hash", "", "", "", ""},
      {"0:1:0:0", "hash", "1234", "", "", ""},
      {"0:2", "threads", "", "", "", ""},
      {"0:2:0", "1234567", "", "", "", ""},
      {"0:3", "multiplexers", "", "", "", ""},
      {"0:3:0", "mx", "", "", "", ""},
      {"0:4", "queues", "id", "type", "ownerKind", "ownerProtocol"},
      {"0:4:0", "owner", "queue", "Tx", "Link", "QUIC"},
      {"0:5", "pools", "id", "type", "", ""},
      {"0:5:0", "hub", "child", "QUIC", "", ""},
      {"0:6", "engines", "id", "", "", ""},
      {"0:6:0", "QUIC", "hub", "", "", ""},
      {"0:6:0:0", "hub", "child", "QUIC", "", ""},
      {"0:7", "databases", "", "", "", ""},
      {"0:7:0", "db", "", "", "", ""},
      {"0:7:0:0", "hosts", "id", "", "", ""},
      {"0:7:0:0:0", "db", "child", "", "", ""},
      {"0:7:0:1", "tables", "id", "", "", ""},
      {"0:7:0:1:0", "db", "child", "", "", ""},
      {"0:7:1", "db2", "", "", "", ""},
      {"0:7:1:0", "hosts", "id", "", "", ""},
      {"0:7:1:0:0", "db2", "child", "", "", ""},
      {"0:7:1:1", "tables", "id", "", "", ""},
      {"0:7:1:1:0", "db2", "child", "", "", ""}
    };
    bool ok = headers && gtk_tree_model_get_n_columns(m_host.model) >= 6 &&
      gtk_tree_view_get_n_columns(m_host.details) == 2 &&
      checkDetail_("id", "heap", false) &&
      checkDetail_("size", "128", true) &&
      checkDetail_("partition", "7", true) &&
      checkDetail_("sharded", "true", false) &&
      checkDetailOrder_({"id", "size", "alignment", "partition", "sharded"}) &&
      checkDetail_("allocated", "0", true) &&
      checkDetail_("rag", "Off", false);
    for (const auto &row: rows) {
      GtkTreeIter iter;
      bool found = gtk_tree_model_get_iter_from_string(
	m_host.model, &iter, row[0]);
      if (!found) log(row[0], " not found");
      ok &= found;
      if (!found) continue;
      if (ZuCSpan{row[0]} == "0:7:0" ||
	  ZuCSpan{row[0]} == "0:7:1") {
	ZGtk::Value rag;
	gtk_tree_model_get_value(m_host.model, &iter, 0, &rag);
	bool matches = rag.get_int() == (ZuCSpan{row[0]} == "0:7:0" ?
	  Ztc::RAG::Green : Ztc::RAG::Amber);
	if (!matches) log("database RAG differs from telemetry state");
	ok &= matches;
      }
      auto path = gtk_tree_model_get_path(m_host.model, &iter);
      auto text = gtk_tree_path_to_string(path);
      ok &= ZuCSpan{text} == row[0];
      g_free(text);
      gtk_tree_path_free(path);
      for (unsigned col = 1; col < 6; ++col) {
	ZGtk::Value value;
	gtk_tree_model_get_value(m_host.model, &iter, col, &value);
	bool matches = ZuCSpan{value.get_string()} == row[col];
	if (!matches) log(row[0], " column ", col, " expected ",
	  row[col], " got ", value.get_string());
	ok &= matches;
      }
    }
    struct Disclosure {
      Driver *driver;
      ZtArray<GtkTreeIter, ZtArrayHeapID<"ZDash.TestDisclosure">> opened;
    } disclosure{this, {}};
    gtk_tree_model_foreach(m_host.model, [](
	GtkTreeModel *model, GtkTreePath *, GtkTreeIter *iter, gpointer p) -> gboolean {
      auto &d = *static_cast<Disclosure *>(p);
      auto &host = d.driver->m_host;
      if (gtk_tree_model_iter_has_child(model, iter) && !host.expanded_(*iter) &&
	  host.expand_(*iter, true)) d.opened << *iter;
      return false;
    }, &disclosure);
    // Use a row from each populated table, including the nested tables.
    static const char *tableRows[]{
      "0:0:0", "0:0:0:0", "0:1:0", "0:1:0:0", "0:2:0", "0:3:0",
      "0:4:0", "0:5:0", "0:6:0", "0:6:0:0", "0:7:0", "0:7:0:0:0", "0:7:0:1:0"
    };
    for (auto path : tableRows) {
      GtkTreeIter iter;
      auto view = lookup(path, iter) ? m_host.table_(iter) : nullptr;
      if (!view) {
	log("No browser table for ", path);
	ok = false;
	continue;
      }
      for (int i = 0, n = gtk_tree_view_get_n_columns(view); i < n; ++i) {
	auto col = gtk_tree_view_get_column(view, i);
	if (ZuCSpan{gtk_tree_view_column_get_title(col)} != "RAG") continue;
	log("Redundant RAG column at ", path);
	ok = false;
      }
    }
    for (unsigned i = disclosure.opened.length(); i--;)
      m_host.expand_(disclosure.opened[i], false);
    GtkTreeIter dbs;
    if (gtk_tree_model_get_iter_from_string(m_host.model, &dbs, "0:7")) {
      ok &= gtk_tree_model_iter_n_children(m_host.model, &dbs) == 2;
      for (unsigned i = 0; i < 2; ++i) {
	GtkTreeIter db;
	if (!gtk_tree_model_iter_nth_child(m_host.model, &db, &dbs, i)) {
	  ok = false;
	  continue;
	}
	ok &= gtk_tree_model_iter_n_children(m_host.model, &db) == 2;
	for (unsigned j = 0; j < 2; ++j) {
	  GtkTreeIter group;
	  bool found = gtk_tree_model_iter_nth_child(
	    m_host.model, &group, &db, j);
	  ok &= found;
	  if (found)
	    ok &= gtk_tree_model_iter_n_children(m_host.model, &group) ==
	      (i == 0 && j == 1 ? 3 : 1);
	}
      }
    } else ok = false;
    return ok;
  }

  void feed_(unsigned phase, unsigned batch = 0) {
    auto deliver = [this](Frame frame) {
      if (!m_host.receive_(ZuBSpan{frame->data(), frame->length}, true))
	m_failed = true;
      // The ring owns bytes, not the input buffer or its reference.
      ZuClear(frame->data(), frame->length);
    };
    auto complete = [this, &deliver](Ztc::Group::T group, uint64_t capture = 0,
	uint32_t expected = UINT32_MAX, bool incomplete = false) {
      auto sub = m_host.subscription_("test-a", "publisher", unsigned(group));
      Ztc::Builder builder{Frame{allocFrame()}};
      auto nested = builder.startNested();
      auto eos = Zfb::save(builder,
	Ztc::EOS{ZuID{"publisher"}, 123, incomplete, capture, expected});
      builder.finish(Ztc::saveMsg(builder, nested, Ztc::Body::EOS,
	eos, sub, "test-a", 2));
      deliver(builder.buf());
    };
    auto telemetry = [&deliver, phase](ZuCSpan device, uint64_t generation,
	int rag, bool shutdown = false) {
      Ztc::Builder builder{Frame{allocFrame()}};
      auto builderNested = builder.startNested();
      auto dev = device;
      auto id = builder.string("publisher");
      auto value = shutdown ? Zfb::save(builder, Ztc::Shutdown{}) :
	Zfb::save(builder, Ztc::AppTelemetry{
	  .version = "test", .startTime = ZuDateTime{2026, 10, 1, 12, 34,
            phase == 12 ? 57 : 56, 123456789},
	  .ztcver = ZuSemVer{12, 34, 567},
	  .rag = Ztc::RAG::T(rag)});
      auto tel = Ztc::saveTelemetry(builder, id, 0,
	shutdown ? Ztc::TelemetryBody::Shutdown :
	  Ztc::TelemetryBody::AppTelemetry, value);
      builder.finish(Ztc::saveMsg(builder, builderNested, Ztc::Body::Telemetry,
	tel, 1, dev, generation));
      deliver(builder.buf());
    };
    // Exercise every concrete row allocator, placeholder parent and payload.
    auto send = [this]<typename T>(const T &data, uint64_t capture = 0) {
      constexpr auto group = []() {
        using namespace Ztc;
        if constexpr (ZuIsSame<T, Ztc::HeapTelemetry>{}) return Group::Heap;
        else if constexpr (ZuIsSame<T, Ztc::HashTelemetry>{}) return Group::Hash;
        else if constexpr (ZuIsSame<T, Ztc::ThreadTelemetry>{}) return Group::Thread;
        else if constexpr (ZuIsSame<T, Ztc::MxTelemetry>{}) return Group::Mx;
        else if constexpr (ZuIsSame<T, Ztc::QueueTelemetry>{}) return Group::Queue;
        else if constexpr (ZuIsSame<T, Ztc::DBTelemetry>{} ||
          ZuIsSame<T, Ztc::DBHostTelemetry>{} ||
          ZuIsSame<T, Ztc::DBTableTelemetry>{}) return Group::DB;
        else return Group::Hub;
      }();
      auto subID = m_host.subscription_("test-a", "publisher", unsigned(group));
      if (!subID) { m_failed = true; return; }
      Ztc::Builder builder{Frame{allocFrame()}};
      auto builderNested = builder.startNested();
      auto device = "test-a";
      auto id = builder.string("publisher");
      auto value = Zfb::save(builder, data);
      auto tel = Ztc::saveTelemetry(builder, id, 0,
        Ztc::TelemetryValue::Index<T>{},
        value, capture);
      builder.finish(Ztc::saveMsg(builder, builderNested, Ztc::Body::Telemetry,
        tel, subID, device, 2));
      auto frame = builder.buf();
      // Exercise production filtering through independently admitted groups.
      if (!Ztc::msg(ZuBSpan{frame->data(), frame->length}) ||
          !m_host.receive_(ZuBSpan{frame->data(), frame->length}, true))
        m_failed = true;
      ZuClear(frame->data(), frame->length);
    };
    switch (phase) {
      case 1:
	{
	  auto frame = m_host.request_();
	  auto msg = Ztc::msg(ZuBSpan{frame->data(), frame->length});
	  auto req = msg && Ztc::msgBody(msg).tag() == Ztc::Body::Request ?
	    Ztc::msgBody(msg).get<Ztc::Body::Request>() : Zfb::View<Ztc::Request>{};
	  if (!req || msg.get<Ztc::ZfField(Msg, deviceID)>() ||
	    req.get<Ztc::ZfField(Request, id)>() ||
	      req.get<Ztc::ZfField(Request, group)>() != Ztc::Group::App ||
		!req.get<Ztc::ZfField(Request, subscribe)>() ||
	      !req.get<Ztc::ZfField(Request, interval)>()) {
	    m_failed = true;
	    m_host.stop();
	    return;
	  }
	}
	telemetry("test-a", 1, Ztc::RAG::Green);
	telemetry("test-b", 1, Ztc::RAG::Green);
	break;
      case 2: {
	Ztc::Builder builder{Frame{allocFrame()}};
	auto builderNested = builder.startNested();
	auto eos = Zfb::save(builder, Ztc::EOS{ZuID{"inventory"}, 0});
	builder.finish(Ztc::saveMsg(builder, builderNested, Ztc::Body::EOS,
	  eos, 1));
	deliver(builder.buf());
      } break;
      case 3:
	for (unsigned i = 0; i < Burst; ++i)
	  telemetry("test-a", 1, Ztc::RAG::Red);
	break;
      case 4:
	telemetry("test-b", 1, Ztc::RAG::Off, true);
	telemetry("test-a", 2, Ztc::RAG::Green);
	telemetry("test-a", 1, Ztc::RAG::Red); // obsolete generation
	break;

      case QueueAction: {
	auto queue = sample<Ztc::QueueTelemetry>();
	queue.count = 55;
	send(queue, 4000000000);
      } break;
      case LinkAction: {
	auto link = sample<Ztc::LinkTelemetry>();
	link.rxCalls = 160;
	send(link, 4000000000);
      } break;
      case EngineAction: {
	auto engine = sample<Ztc::HubTelemetry>();
	engine.nLinks = 2;
	send(engine, 4000000000);
      } break;
      case PoolAction: {
	auto pool = sample<Ztc::PoolTelemetry>();
	pool.idle = 5;
	send(pool, 4000000000);
      } break;
      case MxAction: {
	auto mx = sample<Ztc::MxTelemetry>();
	mx.state = Ztc::HubState::Running;
	send(mx, 4000000000);
      } break;
      case 14:
	for (unsigned i = 0; i < 128; ++i) {
	  auto heap = sample<Ztc::HeapTelemetry>();
	  ZtString<> id;
	  id << "scroll-heap-" << (batch * 128 + i);
	  heap.id = id;
	  send(heap);
	  if (!batch && !i) {
	    for (unsigned arena = 1; arena < FullLeafRows; ++arena) {
	      ++heap.partition;
	      send(heap);
	    }
	  }
	}
	break;
      case 5: case 6: case 7: {
	auto hashes = [&send, &complete](uint64_t capture, bool resize) {
	  auto hash = sample<Ztc::HashTelemetry>();
	  send(hash, capture);
	  hash.logicalID = 11;
	  for (unsigned index = 0; index < 3; ++index) {
	    hash.addr = 0x2000 + index;
	    hash.indexID = index;
	    hash.primary = !index;
	    hash.count = index == 2 ? 99 : 100;
	    hash.resized = index == 1 && resize ? 9 : 0;
	    send(hash, capture);
	  }
	  hash.logicalID = 12;
	  hash.id = "scroll-hash";
	  hash.count = 200;
	  hash.resized = 1;
	  for (unsigned index = 0; index < FullLeafRows; ++index) {
	    hash.addr = 0x3000 + index;
	    hash.indexID = index;
	    hash.primary = !index;
	    send(hash, capture);
	  }
	  complete(Ztc::Group::Hash, capture, 4 + FullLeafRows);
	};
	if (phase > 5) {
	  auto heap = sample<Ztc::HeapTelemetry>();
	  heap.id = phase == 6 ? "aaa" :
	    "zzzz-long-heap-key-to-exercise-formatting-buffer-growth";
	  if (phase == 6) {
	    send(heap, 3000000000);
	    send(sample<Ztc::HeapTelemetry>(), 3000000000);
	    complete(Ztc::Group::Heap, 3000000000, 3);
	    hashes(3000000000, true);
	  } else {
	    send(heap);
	    send(sample<Ztc::HeapTelemetry>());
	  }
	  auto db = sample<Ztc::DBTelemetry>();
	  db.state = phase == 6 ? Ztc::DBHostState::Stopping :
	    Ztc::DBHostState::Active;
	  if (phase == 6) {
	    db.sizeBytes = 10 * 1024 * 1024;
	    db.sizeBasis = 1;
	    db.sizeTime = 5000000000;
	    db.nRows = 30;
	    send(db, 5000000000);
	  } else {
	    db.sizeBytes = 11 * 1024 * 1024;
	    db.sizeBasis = 1;
	    db.sizeTime = 7000000000;
	    db.nRows = 40;
	    send(db, 7000000000);
	  }
	  if (phase == 7) {
	    auto sub = m_host.subscription_("test-a", "publisher",
		unsigned(Ztc::Group::Hash));
	    Ztc::Builder ack{Frame{allocFrame()}};
	    auto ackNested = ack.startNested();
	    auto device = "test-a";
	    auto body = Zfb::save(ack, Ztc::Ack{
		ZuID{"publisher"}, 0, 1000, uint8_t(Ztc::AckStatus::Failed)});
	    ack.finish(Ztc::saveMsg(ack, ackNested, Ztc::Body::Ack,
		body, sub, device, 2));
	    deliver(ack.buf());
	    if (!sub || m_host.subscription_("test-a", "publisher",
		unsigned(Ztc::Group::Hash))) m_failed = true;
	    // A late cancelled reply cannot add a row or resurrect its route.
	    Ztc::Builder late{Frame{allocFrame()}};
	    auto lateNested = late.startNested();
	    auto id = late.string("publisher");
	    auto hash = sample<Ztc::HashTelemetry>();
	    hash.addr = 0x5678;
	    auto value = Zfb::save(late, hash);
	    auto tel = Ztc::saveTelemetry(late, id, 0,
		Ztc::TelemetryBody::HashTelemetry, value);
	    late.finish(Ztc::saveMsg(late, lateNested, Ztc::Body::Telemetry,
		tel, sub, device, 2));
	    deliver(late.buf());
	    // Unrelated detail delivery and inventory survive the rejection.
	    send(sample<Ztc::HeapTelemetry>());
	    complete(Ztc::Group::Hub);
	    complete(Ztc::Group::Queue);
	    // Only the engine appears in the next Hub snapshot.
	    send(sample<Ztc::HubTelemetry>());
	  }
	  break;
	}
	// Children create placeholder parents before the real parent records.
	send(sample<Ztc::LinkTelemetry>());
	ZuUnroll::all<Telemetry::TypeList>([&send]<typename T>() {
	  if constexpr (!ZuIsSame<T, Ztc::AppTelemetry>{} &&
	    !ZuIsSame<T, Ztc::AlertTelemetry>{}) send(sample<T>());
	});
	auto arena = sample<Ztc::HeapTelemetry>();
	arena.partition = 8;
	arena.globalHeapMax = 7;
	arena.heapAllocs = 10;
	send(arena, 1000000000);
	send(arena, 1000000000);
	arena.partition = 7;
	arena.heapAllocs = 0;
	send(arena, 1000000000);
	complete(Ztc::Group::Heap, 1000000000, 2);
	hashes(1000000000, false);
	auto thread = sample<Ztc::ThreadTelemetry>();
	thread.tid = 2345678;
	thread.name = "zumd-946e4847b049:timer";
	thread.cpuUsage = 0.9;
	thread.partition = 0;
	thread.sid = 0;
	thread.sysPriority = 0;
	send(thread);
	auto link = sample<Ztc::LinkTelemetry>();
	link.rxCalls = 100;
	send(link, 1000000000);
	link.rxCalls = 140;
	send(link, 3000000000);
	send(link, 3000000000);
	link.id = "idle";
	link.rxCalls = 10000;
	send(link, 1000000000);
	send(link, 3000000000);
	auto queue = sample<Ztc::QueueTelemetry>();
	queue.departureUnit = Ztc::QueueUnit::Bytes;
	queue.outBytes = 100;
	send(queue, 1000000000);
	queue.outBytes = 140;
	queue.full = 7;
	send(queue, 3000000000);
	queue.id = "stall";
	queue.departureUnit = Ztc::QueueUnit::Packets;
	queue.outCount = 100;
	queue.full = 999;
	send(queue, 1000000000);
	send(queue, 3000000000);
	queue.id = "unbounded";
	queue.size = 0;
	queue.occupancyUnit = Ztc::QueueUnit::Buffers;
	queue.capacityUnit = Ztc::QueueUnit::None;
	queue.departureUnit = Ztc::QueueUnit::None;
	queue.fullMeasured = false;
	queue.ownerObjectID = "missing";
	send(queue, 1000000000);
	send(queue, 3000000000);
	queue.id = "zz-red";
	queue.size = 100;
	queue.count = 90;
	queue.occupancyUnit = queue.capacityUnit = Ztc::QueueUnit::Count;
	send(queue, 3000000000);
	// The first DB was created by its children; the second arrives first.
	// Matching child IDs must remain scoped to their own DB.
	auto db = sample<Ztc::DBTelemetry>();
	db.self = "db2";
	db.sizeBytes = 100 * 1024 * 1024;
	db.sizeBasis = 1;
	db.sizeTime = 1000000000;
	send(db, 1000000000);
	auto host = sample<Ztc::DBHostTelemetry>();
	host.dbID = "db2";
	send(host);
	auto active = sample<Ztc::DBTelemetry>();
	active.nRows = 20;
	active.sizeBytes = 10 * 1024 * 1024;
	active.sizeBasis = 1;
	active.sizeTime = 1000000000;
	send(active, 1000000000);
	active.nRows = 22;
	send(active, 3000000000);
	auto table = sample<Ztc::DBTableTelemetry>();
	table.cacheLoads = 1200;
	table.cacheMisses = 10;
	send(table, 1000000000);
	table.cacheLoads = 1230;
	table.cacheMisses = 20;
	send(table, 3000000000);
	table.id = "idle-table";
	table.cacheLoads = 0;
	table.cacheMisses = 100;
	send(table, 1000000000);
	send(table, 3000000000);
	auto cold = sample<Ztc::DBTableTelemetry>();
	cold.id = "cold-table";
	cold.cacheLoads = ZuCmp<uint64_t>::null();
	send(cold, 3000000000);
	table.id = "child";
	table.dbID = "db2";
	send(table);
	// Update one DB, then the other: each retains its row and children.
	db.state = Ztc::DBHostState::Stopping;
	db.sizeTime = 3000000000;
	send(db, 3000000000);
	// Repeated child updates must also find the original rows.
	send(host);
	send(table);
      } break;
      case 10: {
	Ztc::Builder builder{Frame{allocFrame()}};
	auto builderNested = builder.startNested();
	auto device = "test-a";
	auto eos = Zfb::save(builder, Ztc::EOS{ZuID{"publisher"}, 123});
	builder.finish(Ztc::saveMsg(builder, builderNested, Ztc::Body::EOS,
	  eos, 1, device, 2));
	deliver(builder.buf());
	complete(Ztc::Group::Hub);
	complete(Ztc::Group::Queue);
	auto revived = sample<Ztc::QueueTelemetry>();
	revived.id = "stall";
	revived.count = 60;
	send(revived, 5000000000);
      } break;
      case 13: { // Explicit transport loss preserves objects and selection.
	Ztc::Builder builder{Frame{allocFrame()}};
	auto builderNested = builder.startNested();
	auto device = "test-a";
	auto error = Zfb::save(builder, Ztc::Error{
	  Ztc::ErrorMessage{"agent disconnected"}, ZuID{"publisher"},
	  0, int(Ztc::HubError::AgentGone)});
	builder.finish(Ztc::saveMsg(builder, builderNested, Ztc::Body::Error,
	  error, 1, device, 2));
	deliver(builder.buf());
      } break;
      case 11: {
	telemetry("test-a", 3, Ztc::RAG::Green);
	telemetry("test-a", 2, Ztc::RAG::Red); // obsolete transport generation
	Ztc::Builder builder{Frame{allocFrame()}};
	auto builderNested = builder.startNested();
	auto device = "test-a";
	auto id = builder.string("publisher");
	auto heap = sample<Ztc::HeapTelemetry>();
	heap.heapAllocs = 1379;
	auto value = Zfb::save(builder, heap);
	auto tel = Ztc::saveTelemetry(builder, id, 0,
	  Ztc::TelemetryBody::HeapTelemetry, value);
	auto sub = m_host.subscription_("test-a", "publisher",
	  unsigned(Ztc::Group::Heap));
	builder.finish(Ztc::saveMsg(builder, builderNested, Ztc::Body::Telemetry,
	  tel, sub, device, 3));
	deliver(builder.buf());
      } break;
      case 12:
	telemetry("test-a", 3, Ztc::RAG::Green); // actual process replacement
	break;
      case 8:
	telemetry("test-a", 3, Ztc::RAG::Off, true);
	break;
      case 9:
	for (unsigned i = 0; i < Burst; ++i)
	  telemetry("test-a", 3, Ztc::RAG::Green);
	break;
    }
    // Publish completion on GTK after all frames in this phase are queued.
    m_host.gtkRun([this, phase]() {
      if (m_closing) return;
      m_phase = phase;
      wake_();
    });
  }

  bool checkSweep_() {
    auto key = [this](const char *path, ZuCSpan expected, bool zombie = false) {
      GtkTreeIter iter;
      if (!gtk_tree_model_get_iter_from_string(m_host.model, &iter, path))
	return false;
      ZGtk::Value value;
      gtk_tree_model_get_value(m_host.model, &iter, 1, &value);
      return ZuCSpan{value.get_string()} == expected && m_host.zombie_(iter) == zombie;
    };
    if (!key("0:4:0", "owner", true) ||
	!key("0:5:0", "hub", true) ||
	!key("0:6:0:0", "hub", true) ||
	!key("0:6:0", "QUIC")) return false;
    auto header = gtk_window_get_titlebar(m_host.window);
    auto children = gtk_container_get_children(GTK_CONTAINER(header));
    GtkButton *sweep = nullptr;
    for (auto child = children; child; child = child->next) {
      auto widget = GTK_WIDGET(child->data);
      if (ZuCSpan{gtk_widget_get_name(widget)} == "sweep")
	sweep = GTK_BUTTON(widget);
    }
    g_list_free(children);
    GtkTreeIter zombie;
    if (!sweep || !gtk_tree_model_get_iter_from_string(m_host.model, &zombie, "0:4:3") ||
	!m_host.zombie_(zombie) || !m_host.select_(zombie)) return false;
    auto queueView = m_host.table_(zombie);
    if (!queueView) return false;
    GtkTreeIter selected;
    auto selection = gtk_tree_view_get_selection(queueView);
    if (!gtk_tree_selection_get_selected(selection, nullptr, &selected)) return false;
    auto model = gtk_tree_view_get_model(queueView);
    auto path = gtk_tree_model_get_path(model, &selected);
    bool mark = cell_(queueView, 0, gtk_tree_path_get_indices(path)[0], "×  zz-red");
    auto widget = GTK_WIDGET(queueView);
    GdkRectangle area{};
    gtk_tree_view_get_cell_area(queueView, path, gtk_tree_view_get_column(queueView, 0), &area);
    gtk_tree_path_free(path);
    int x, y;
    gtk_tree_view_convert_bin_window_to_widget_coords(queueView, area.x + 5,
      area.y + area.height/2, &x, &y);
    auto tip = g_object_new(GTK_TYPE_TOOLTIP, nullptr);
    gboolean onMark = false, onName = false;
    g_signal_emit_by_name(widget, "query-tooltip", x, y, false, tip, &onMark);
    g_signal_emit_by_name(widget, "query-tooltip", x + 24, y, false, tip, &onName);
    g_object_unref(tip);
    if (!onMark || onName) {
      log("Zombie tooltip did not match the marker bounds");
      return false;
    }
    gtk_button_clicked(m_host.action_());
    if (!mark || !selected_(zombie) || !checkDetail_("rag", "Red", false) ||
	!checkDetail_("depthUnit", "items", false)) return false;
    gtk_button_clicked(sweep);
    GtkTreeIter removed;
    auto detailModel = gtk_tree_view_get_model(m_host.details);
    bool cleared = !gtk_tree_model_iter_n_children(detailModel, nullptr);
    GtkTreeIter retained;
    bool revived = gtk_tree_model_get_iter_from_string(m_host.model, &retained, "0:4:0") &&
      !m_host.zombie_(retained) && m_host.select_(retained) &&
      checkDetail_("id", "stall", false) && checkDetail_("count", "60", true) &&
      checkDetail_("drainRate", "", true);
    return cleared && revived && m_host.select_(m_heap) && key("0:6:0", "QUIC") &&
      !gtk_tree_model_get_iter_from_string(m_host.model, &removed, "0:4:1") &&
      !gtk_tree_model_get_iter_from_string(m_host.model, &removed, "0:5:0") &&
      !gtk_tree_model_get_iter_from_string(m_host.model, &removed, "0:6:0:0");
  }

  void wake_() {
    if (m_closing || m_complete || m_event) return;
    m_event = g_idle_add([](gpointer p) -> gboolean {
      auto app = static_cast<Driver *>(p);
      app->m_event = 0;
      if (app->m_host.pending_()) ++app->m_pendingEvents;
      app->check_();
      return G_SOURCE_REMOVE;
    }, this);
  }

  // A GLib event (not a scheduler job) proves the front end keeps dispatching
  // after each ring drain, including an empty drain and snapshot completion.
  void check_() {
    if (m_closing) return;
    if (m_failed) { m_host.stop(); return; }
    if (m_host.pending_()) return;
    if (m_local) {
      unsigned phase = m_phase;
      if (!phase || phase == m_checked) return;
      if (m_mapped && phase == 7 && !m_painted) return;
      auto src = m_host.source_("test-a", "publisher");
      bool ok = phase == 8 ? !src.identity && !src.count :
	src.identity && src.generation ==
          (phase == 11 || phase == 12 ? 3 : phase >= 4 ? 2 : 1) &&
	src.count == (phase >= 4 ? 1 : 2);
      if (ok && phase != 8) {
	if (phase == 1) {
	  gint width, height;
	  gtk_window_get_default_size(m_host.window, &width, &height);
	  ok &= width >= 1600 && height >= 900 &&
	    gtk_paned_get_position(GTK_PANED(gtk_bin_get_child(GTK_BIN(m_host.window)))) >= 900;
	}
	if (phase == 1) {
	  GtkTreeIter root;
	  ok &= gtk_tree_model_get_iter_from_string(m_host.model, &root, "0");
	  ok &= gtk_tree_model_iter_n_children(m_host.model, &root) == 0;
	  ok &= !gtk_tree_model_iter_has_child(m_host.model, &root);
	  ok &= bool(m_host.header_(root));
	}
	if (phase == 1) {
	  GtkTreeIter root;
	  ok &= gtk_tree_model_iter_nth_child(m_host.model, &root, nullptr, src.row) &&
	    m_host.select_(root);
	  ok &= checkDetail_("startTime", "2026/10/01 12:34:56.123456789", false) &&
	    checkDetail_("ztcver", "12.34.567", false);
	}
	if (phase == 1) m_row = src.identity;
	else if (phase != 12) ok &= src.identity == m_row;
	ok = ok && src.rag ==
	  (phase == 3 ? Ztc::RAG::Red :
            phase == 13 ? Ztc::RAG::Off : Ztc::RAG::Green);
	GtkTreeIter iter;
	ok = ok && gtk_tree_model_iter_nth_child(
	  m_host.model, &iter, nullptr, src.row);
	if (ok) {
	  auto path = gtk_tree_model_get_path(m_host.model, &iter);
	  ok = gtk_tree_path_get_depth(path) == 1 &&
	    gtk_tree_path_get_indices(path)[0] == src.row;
	  gtk_tree_path_free(path);
	  ZGtk::Value publisher, device;
	  gtk_tree_model_get_value(m_host.model, &iter,
	    m_host.publisherCol, &publisher);
	  // Consume borrowed model text before another text read reuses its buffer.
	  ok = ok && ZuCSpan{publisher.get_string()} == "publisher";
	  gtk_tree_model_get_value(m_host.model, &iter,
	    m_host.deviceCol, &device);
	  ok = ok && ZuCSpan{device.get_string()} == "test-a";
	}
      }
      if (ok && phase == 8)
	ok = !gtk_tree_model_iter_n_children(m_host.model, nullptr) &&
	  !gtk_tree_model_iter_n_children(gtk_tree_view_get_model(m_host.details), nullptr);
      if (ok && phase == 2)
	// Retirement must release expanded descendants while siblings remain.
	expandAll_();
      if (ok && phase == 5) {
	unsigned rows = 0;
	gtk_tree_model_foreach(m_host.model, [](
	    GtkTreeModel *model, GtkTreePath *, GtkTreeIter *iter,
	    gpointer data) -> gboolean {
	  ++*static_cast<unsigned *>(data);
	  int cols = gtk_tree_model_get_n_columns(model);
	  for (int col = 0; col < cols; ++col) {
	    ZGtk::Value value;
	    gtk_tree_model_get_value(model, iter, col, &value);
	  }
	  return false;
	}, &rows);
	// Every non-alert telemetry kind must have a visible row.
	ok = rows >= Telemetry::TypeList::N - 1 && checkKeys_();
	GtkTreeIter heap;
	ok &= gtk_tree_model_get_iter_from_string(m_host.model, &heap, "0:0:0:0");
	m_heap = heap;
	m_notificationsBefore = m_notifications;
	ok &= selectAction_(QueueAction);
      }
      if (ok && phase >= QueueAction && phase < ActionEnd) {
	auto &check = ActionChecks[phase - QueueAction];
	ok &= checkDetail_(check.field, check.value, check.numeric) &&
	  actionPosition_(check.label, false);
	if (ok) ok = phase + 1 == ActionEnd ? m_host.select_(m_heap) : selectAction_(phase + 1);
      }
      if (ok && phase == 6) ok &= checkDetail_("id", "heap", false);
      if (ok && phase == 7) {
	ok &= checkDetail_("state", "Active", false) &&
	  checkDetail_("rag", "Green", false) &&
	  checkDetail_("sizeBytes", "11.00 MiB", true) &&
	  checkDetail_("growthRate", "524288.00", true);
	GtkTreeIter db;
	ok &= gtk_tree_model_get_iter_from_string(m_host.model, &db, "0:7:0");
	if (auto databases = m_host.table_(db)) {
	  auto growth = gtk_tree_view_get_column(databases, 6);
	  gtk_tree_view_column_clicked(growth);
	  gtk_tree_view_column_clicked(growth);
	  ok &= cell_(databases, 6, 0, "524288.00") && selected_(db);
	} else ok = false;
      }
      if (ok && (phase == 6 || phase == 7)) {
	GtkTreeIter heaps, db, hashes;
	ok &= gtk_tree_model_get_iter_from_string(m_host.model, &heaps, "0:0");
	ok &= gtk_tree_model_iter_n_children(m_host.model, &heaps) == phase - 4;
	GtkTreeIter heapID;
	ok &= gtk_tree_model_iter_parent(m_host.model, &heapID, &m_heap) &&
	  gtk_tree_model_iter_n_children(m_host.model, &heapID) == 2;
	ok &= gtk_tree_model_get_iter_from_string(m_host.model, &hashes, "0:1");
	ok &= gtk_tree_model_iter_n_children(m_host.model, &hashes) == 3;
	ok &= gtk_tree_model_get_iter_from_string(m_host.model, &db, "0:7:0");
	ZGtk::Value rag;
	gtk_tree_model_get_value(m_host.model, &db, 0, &rag);
	ok &= rag.get_int() == (phase == 6 ? Ztc::RAG::Amber : Ztc::RAG::Green);
	ok &= m_notifications > m_notificationsBefore;
	// The persistent iterator and selection follow the original object after
	// a new sorted sibling changes its path; updates do not replace that row.
	auto path = gtk_tree_model_get_path(m_host.model, &m_heap);
	auto text = gtk_tree_path_to_string(path);
	ok &= ZuCSpan{text} == "0:0:1:0";
	g_free(text);
	if (phase == 6) ok &= selected_(m_heap);
	gtk_tree_path_free(path);
	ZGtk::Value value;
	gtk_tree_model_get_value(m_host.model, &m_heap, 1, &value);
	ok &= ZuCSpan{value.get_string()} == "128";
	if (phase == 6)
	  ok &= m_host.expanded_(heaps) && m_host.expand_(heaps, false) &&
	    !m_host.expanded_(heaps) && checkDetail_("id", "heap", false);
	else
	  ok &= !m_host.expanded_(heaps) && m_host.expand_(heaps, true) &&
	    m_host.expanded_(heaps) && checkFormatting_();
	if (phase == 6) {
	  ok &= m_host.select_(heapID) && checkDetail_("allocated", "", true) &&
	    m_host.expand_(heaps, false);
	  GtkTreeIter logical, index;
	  ok &= gtk_tree_model_get_iter_from_string(m_host.model, &logical, "0:1:1") &&
	    m_host.select_(logical) && checkDetail_("count", "100", true) &&
	    checkDetail_("resizes", "9", true) &&
	    gtk_tree_model_get_iter_from_string(m_host.model, &index, "0:1:1:1") &&
	    m_host.select_(index) && checkDetail_("resized", "9", true) &&
	    checkDetailOrder_({"id", "addr", "logicalID", "indexID", "primary", "shadow"}) &&
	    checkDetail_("logicalID", "11", true) && checkDetail_("indexID", "1", true) &&
	    checkDetail_("primary", "false", false);
	  ok &= m_host.select_(db);
	  ok &= checkDetail_("state", "Stopping", false) &&
	    checkDetail_("rag", "Amber", false);
	}
      }
      if (ok && phase == 7) {
	auto path = gtk_tree_model_get_path(m_host.model, &m_heap);
	ok &= m_host.select_(m_heap);
	m_savedHeap = gtk_tree_row_reference_new(m_host.model, path);
	gtk_tree_path_free(path);
	if (m_mapped) {
	  GtkTreeIter heaps;
	  ok &= gtk_tree_model_get_iter_from_string(m_host.model, &heaps, "0:0") &&
	    m_host.expand_(heaps, false) && !m_host.expanded_(heaps);
	}
      }
      if (ok && (phase == 10 || phase == 13 || phase == 11)) {
	GtkTreeIter parent;
	ok &= gtk_tree_row_reference_valid(m_savedHeap) && selected_(m_heap) &&
	  gtk_tree_model_iter_parent(m_host.model, &parent, &m_heap) &&
	  m_host.expanded_(parent) && checkDetail_("id", "heap", false) &&
	  checkDetail_("allocated", phase == 11 ? "1,379" : "0", true);
      }
      if (ok && phase == 14) {
	if (m_longBatch < 15) {
	  auto next = ++m_longBatch;
	  m_phase = 0;
	  m_host.rxRun([this, next]() { feed_(14, next); });
	  return;
	}
	GtkTreeIter heaps, hashes;
	ok &= gtk_tree_model_get_iter_from_string(m_host.model, &heaps, "0:0") &&
	  gtk_tree_model_get_iter_from_string(m_host.model, &hashes, "0:1") &&
	  gtk_tree_model_iter_n_children(m_host.model, &heaps) >= 2048;
	if (ok && !m_longOpened) {
	  // Receive the whole long table while folded, then lay it out once.
	  ok = !m_host.expanded_(heaps) && !m_host.table_(m_heap) &&
	    checkDetail_("id", "heap", false) && m_host.expand_(heaps, true);
	  m_longOpened = ok;
	}
	if (ok && !m_fullLeavesChecked) {
	  GtkTreeIter manyArenas, manyIndices;
	  ok = findLeaf_(heaps, "scroll-heap-0", manyArenas) &&
	    findLeaf_(hashes, "scroll-hash", manyIndices);
	  if (ok && !m_fullLeavesOpened) {
	    ok = m_host.expand_(hashes, true) && m_host.expand_(manyArenas, true) &&
	      m_host.expand_(manyIndices, true);
	    if (ok) { m_fullLeavesOpened = true; return; }
	  }
	  if (ok) {
	    ok = checkFullLeafTable_(manyArenas) && checkFullLeafTable_(manyIndices) &&
	      m_host.expand_(manyArenas, false) && m_host.expand_(manyIndices, false);
	    m_fullLeavesChecked = ok;
	    gtk_container_check_resize(GTK_CONTAINER(m_host.window));
	  }
	}
	if (ok) {
	  GtkTreeIter last, heapID;
	  auto n = gtk_tree_model_iter_n_children(m_host.model, &heaps);
	  if (!gtk_tree_model_iter_nth_child(m_host.model, &last, &heaps, n - 1) ||
	      !gtk_tree_model_iter_parent(m_host.model, &heapID, &m_heap)) {
	    m_failed = true;
	    m_host.stop();
	    return;
	  }
	  auto table = m_host.table_(last);
	  auto arena = m_host.table_(m_heap);
	  auto summary = m_host.table_(heapID);
	  auto outer = gtk_bin_get_child(GTK_BIN(m_host.browser));
	  auto header = m_host.header_(heaps);
	  if (!table || !arena || !summary || !header) {
	    m_failed = true;
	    m_host.stop();
	    return;
	  }
	  auto inner = gtk_widget_get_parent(GTK_WIDGET(table));
	  while (inner && ZuCSpan{gtk_widget_get_name(inner)} != "zdash-list-scroll")
	    inner = gtk_widget_get_parent(inner);
	  if (!inner) {
	    log("Missing shared heap scrollbar");
	    m_failed = true;
	    m_host.stop();
	    return;
	  }
	  auto scrollY = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(outer));
	  auto tableY = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(inner));
	  if (gtk_adjustment_get_upper(tableY) < 10000) return;
	  auto bar = gtk_scrolled_window_get_vscrollbar(GTK_SCROLLED_WINDOW(inner));
	  auto layout = gtk_widget_get_parent(inner);
	  auto widgets = gtk_container_get_children(GTK_CONTAINER(layout));
	  auto headingScroll = widgets ? GTK_WIDGET(widgets->data) : nullptr;
	  g_list_free(widgets);
	  if (!headingScroll) {
	    log("Missing fixed heap headings");
	    m_failed = true;
	    m_host.stop();
	    return;
	  }
	  auto headings = GTK_TREE_VIEW(gtk_bin_get_child(GTK_BIN(headingScroll)));
	  ok &= selected_(m_heap) && gtk_tree_view_get_headers_visible(headings) &&
	    gtk_widget_get_visible(bar);
	  auto heading = gtk_tree_view_column_get_button(gtk_tree_view_get_column(headings, 0));
	  int headingX = 0, headingY = 0, x = 0, y = 0;
	  ok &= gtk_widget_get_mapped(heading) &&
	    gtk_widget_translate_coordinates(heading, inner, 0, 0, &headingX, &headingY);
	  gtk_adjustment_set_value(tableY, 0);
	  int summaryY = 0, arenaY = 0;
	  ok &= gtk_widget_translate_coordinates(GTK_WIDGET(summary), inner, 0, 0, &x, &summaryY) &&
	    gtk_widget_translate_coordinates(GTK_WIDGET(arena), inner, 0, 0, &x, &arenaY);
	  gtk_adjustment_set_value(tableY, 32);
	  ok &= gtk_widget_translate_coordinates(GTK_WIDGET(summary), inner, 0, 0, &x, &y) &&
	    y == summaryY - 32 &&
	    gtk_widget_translate_coordinates(GTK_WIDGET(arena), inner, 0, 0, &x, &y) &&
	    y == arenaY - 32;
	  gtk_adjustment_set_value(tableY, 5000);
	  ok &= gtk_adjustment_get_value(tableY) == 5000 && gtk_widget_get_mapped(heading) &&
	    gtk_widget_translate_coordinates(heading, inner, 0, 0, &x, &y) && y == headingY;
	  if (!ok) log("Nested scrollbar or heading position");
	  GtkTreePath *first = nullptr;
	  auto clip = gtk_bin_get_child(GTK_BIN(inner));
	  gtk_widget_translate_coordinates(clip, GTK_WIDGET(table), 5, 0, &x, &y);
	  gtk_tree_view_convert_widget_to_bin_window_coords(table, x, y, &x, &y);
	  if (gtk_tree_view_get_path_at_pos(table, x, y, &first, nullptr, nullptr, nullptr)) {
	    ok &= gtk_tree_path_get_indices(first)[0] > 0;
	    if (!checkScrolledHeapDisclosure_(table, heaps, first, GTK_SCROLLED_WINDOW(inner),
		gtk_tree_view_get_column(headings, 0))) {
	      log("Scrolled heap did not open and close at the same position");
	      ok = false;
	    }
	    gtk_tree_path_free(first);
	  } else ok = false;
	  table = m_host.table_(last);
	  summary = m_host.table_(heapID);
	  arena = m_host.table_(m_heap);
	  if (!table || !summary || !arena) {
	    m_failed = true;
	    m_host.stop();
	    return;
	  }

	  // A category without a health marker keeps both table runs at its indent.
	  auto label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(header)));
	  bool aligned = ZuCSpan{gtk_label_get_text(label)} == "▾  Heaps" &&
	    gtk_widget_translate_coordinates(header, GTK_WIDGET(table), 0, 0, &x, &y) && x == 0 &&
	    gtk_widget_translate_coordinates(header, GTK_WIDGET(summary), 0, 0, &x, &y) && x == 0;
	  if (!aligned) log("Category/table horizontal offset: ", x);
	  ok &= aligned;
	  ZGtk::Value heapRAG;
	  gtk_tree_model_get_value(m_host.model, &heapID, 0, &heapRAG);
	  aligned = gtk_widget_translate_coordinates(GTK_WIDGET(summary), GTK_WIDGET(arena),
	    0, 0, &x, &y) && heapRAG.get_int() == Ztc::RAG::Off && x == -26;
	  if (!aligned) log("Heap group/arena horizontal offset: ", x);
	  ok &= aligned && cell_(arena, 0, 0, "●  7");

	  auto viewport = gtk_bin_get_child(GTK_BIN(outer));
	  auto rows = gtk_bin_get_child(GTK_BIN(viewport));
	  ok &= gtk_widget_translate_coordinates(header, rows, 0, 0, &x, &y);
	  gtk_adjustment_set_value(scrollY, y + 1);
	  auto children = gtk_container_get_children(GTK_CONTAINER(m_host.browser));
	  GtkWidget *pin = nullptr;
	  for (auto c = children; c; c = c->next) {
	    auto widget = GTK_WIDGET(c->data);
	    if (ZuCSpan{gtk_widget_get_name(widget)} == "zdash-pin") pin = widget;
	  }
	  g_list_free(children);
	  ok &= pin && gtk_widget_get_visible(pin);
	  if (pin) gtk_button_clicked(GTK_BUTTON(pin));
	  ok &= !m_host.expanded_(heaps) && m_host.select_(m_heap);
	  auto focused = m_host.table_(m_heap);
	  auto next = m_host.header_(hashes);
	  ok &= focused && next && press_(GTK_WIDGET(focused), GDK_KEY_Tab) &&
	    gtk_widget_has_focus(next) && m_host.select_(m_heap);
	}
      }
      if (ok && phase == 10) ok &= checkSweep_();
      if (ok && phase == 12) {
	GtkTreeIter root;
	ok &= !gtk_tree_row_reference_valid(m_savedHeap) &&
	  gtk_tree_model_get_iter_from_string(m_host.model, &root, "0") &&
	  !gtk_tree_model_iter_n_children(m_host.model, &root) &&
	  !gtk_tree_model_iter_n_children(
	    gtk_tree_view_get_model(m_host.details), nullptr);
	gtk_tree_row_reference_free(m_savedHeap);
	m_savedHeap = nullptr;
      }
      if (!ok) {
	m_failed = true;
	ZiLOG(Error, "zdash", ([phase](auto &s) {
	  s << "hidden test phase " << phase << " failed";
	}));
	m_host.stop();
	return;
      }
      m_checked = phase;
      if (phase == 3 && !m_wrapped) {
	// Keep bounded, acknowledged bursts until GTK has decoded a record
	// spanning the mirrored mapping boundary, not just crossed the head.
	m_phase = 0; // wait for Rx to publish the next complete burst
	m_checked = 0;
	m_host.rxRun([this]() { feed_(3); });
	return;
      }
      if (phase == 5 || (phase >= QueueAction && phase + 1 < ActionEnd)) {
	// Capture geometry only after GTK has painted the newly selected action.
	m_actionPhase = phase == 5 ? QueueAction : phase + 1;
	gtk_widget_queue_draw(GTK_WIDGET(m_host.action_()));
	return;
      }
      if (phase != 8) {
	unsigned next = phase == MxAction ? 6 : phase == 7 ? (m_mapped ? 14 : 10) :
	  phase == 14 ? 10 : phase == 10 ? 13 :
	  phase == 13 ? 11 : phase == 11 ? 12 : phase == 12 ? 8 : phase + 1;
	m_host.rxRun([this, next]() { feed_(next); });
	return;
      }
      m_shutdownPending = true;
      m_host.rxRun([this]() { feed_(9); });
      return;
    } else if (m_live ? !checkLive_() :
	!gtk_tree_model_iter_n_children(m_host.model, nullptr)) return;
    m_complete = true;
    // Exercise the real GTK close-event path on the isolated display.
    gtk_window_close(m_host.window);
  }


private:
  // Rx failure is published before each GTK phase handoff.
  bool m_local = false;
  bool m_mapped = false;
  bool m_live = false;
  ZtString<ZtStringHeapID<"ZDash.TestSource">> m_liveDevice;
  ZtString<ZtStringHeapID<"ZDash.TestSource">> m_livePublisher;
  unsigned m_livePhase = 0;
  unsigned m_longBatch = 0;
  uint64_t m_liveGeneration = 0;
  ZmAtomic<unsigned> m_failed = false;
  ZmAtomic<unsigned> m_inventoryReqs = 0;
  ZmAtomic<unsigned> m_detailReqs = 0;
  ZmAtomic<unsigned> m_cancels = 0;
  // GTK-owned until session() has drained both owners.
  ZDash::ModuleHost m_host;
  const void *m_row = nullptr;
  GThread *m_gtkThread = nullptr;
  GtkTreeIter m_heap;
  GtkTreeRowReference *m_savedHeap = nullptr;
  unsigned m_notifications = 0;
  unsigned m_notificationsBefore = 0;
  unsigned m_actionLabels = 0;
  unsigned m_actionLabelsBefore = 0;
  unsigned m_actionPhase = 0;
  int m_actionX = 0;
  int m_actionWidth = 0;
  unsigned m_partialDrains = 0;
  unsigned m_pendingEvents = 0;
  unsigned m_phase = 0;
  unsigned m_checked = 0;
  guint m_event = 0;
  bool m_complete = false;
  bool m_closed = false;
  bool m_painted = false;
  bool m_wrapped = false;
  bool m_longOpened = false;
  bool m_fullLeavesOpened = false;
  bool m_fullLeavesChecked = false;
  bool m_closing = false;
  bool m_shutdownPending = false;
};

extern "C" ZuExport_API ZDash::Module *ZdashModule()
{
  return new Driver;
}
