//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdash_browser_HH
#define zdash_browser_HH

namespace GtkTree {

class Browser : private BrowserFields {
  enum { TableMaxHeight = 320, ExpanderWidth = 24, CellPad = 2 };
  static constexpr char ZombieMark[] = "×";
  using Rows = ZtArray<GtkTreeIter, ZtArrayHeapID<"ZDash.Rows">>;
  struct Section;
  struct Run : public ZmHeap<Run> {
    friend inline ZuStringT<"ZDash.Run"> ZmHeapID(Run *);
    Section *section;
    GtkWidget *scroll;
    GtkTreeView *view;
    GtkListStore *store;
    GtkCellRenderer *expander = nullptr;
    GtkTreeViewColumn *expandCol = nullptr;
    Rows rows;
    Run(Section *section_, GtkWidget *scroll_, GtkTreeView *view_, GtkListStore *store_) :
      section{section_}, scroll{scroll_}, view{view_}, store{store_} { }
  };
  struct Section : public ZmHeap<Section> {
    friend inline ZuStringT<"ZDash.Section"> ZmHeapID(Section *);
    Browser *browser;
    GtkTreeRowReference *ref;
    GtkTreeIter iter{};
    GtkBox *box;
    GtkWidget *header = nullptr;
    GtkWidget *label = nullptr;
    GtkBox *body;
    GtkWidget *content;
    GtkScrolledWindow *listScroll = nullptr;
    Run *listHeadings = nullptr;
    ZtArray<Run *, ZtArrayHeapID<"ZDash.Runs">> runs;
    bool open = false;
    bool dirty = true;
    unsigned order = Identity;
    bool descending = false;
    bool laidOut = false;
    int widths[NColumns]{};

    Section(Browser *browser_, GtkTreeRowReference *ref_, GtkTreeIter iter_,
	GtkBox *box_, GtkBox *body_) :
      browser{browser_}, ref{ref_}, iter{iter_}, box{box_}, body{body_},
      content{GTK_WIDGET(body_)} { }
    ~Section() {
      gtk_tree_row_reference_free(ref);
      gtk_widget_destroy(GTK_WIDGET(box));
      g_object_unref(box);
      for (auto run : runs) {
	g_object_unref(run->store);
	delete run;
      }
      if (listHeadings) {
	g_object_unref(listHeadings->store);
	delete listHeadings;
      }
    }
    template <typename Fn> void eachRun(Fn fn) {
      if (listHeadings) fn(listHeadings);
      for (auto run : runs) fn(run);
    }
  };
  using Sections = ZtArray<Section *, ZtArrayHeapID<"ZDash.Sections">>;
  using SectionIndex = ZmLHashKV<const void *, Section *,
    ZmLHashLocal<>>;

public:
  void init(GtkOverlay *overlay, GtkScrolledWindow *scroll, GtkBox *rows,
      GtkBox *actions, GtkTreeView *detailView, Model *model, Details *details) {
    m_overlay = overlay;
    m_rows = rows;
    gtk_widget_set_name(GTK_WIDGET(rows), "zdash-rows");
    m_detailView = detailView;
    for (int i = 0, n = gtk_tree_view_get_n_columns(detailView); i < n; ++i)
      heading(gtk_tree_view_get_column(detailView, i));
    m_model = model;
    m_details = details;
    details->display(detail);
    details->decorate({this, [](Browser *self, GtkTreeIter iter, ZuCSpan field) -> const char * {
      int type = 0;
      if (field == "id" || field == "ID" || field == "addr" || field == "name" ||
	  field == "self") type = accent(iter);
      else if (field == "Owner") type = ownerAccent(iter);
      else if (field == "rag" || field == "RAG") return self->color(severity(iter));
      return type ? self->color(type) : nullptr;
    }});
    m_action = gtk_button_new();
    auto actionStyle = gtk_css_provider_new();
    gtk_css_provider_load_from_data(actionStyle,
      "button { margin-left: 0; margin-right: 0; padding-left: 12px; padding-right: 12px; "
      "border-left-width: 1px; border-right-width: 1px; }", -1, nullptr);
    gtk_style_context_add_provider(gtk_widget_get_style_context(m_action),
      GTK_STYLE_PROVIDER(actionStyle), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(actionStyle);
    m_actionStatus = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(m_actionStatus), 0);
    gtk_label_set_ellipsize(GTK_LABEL(m_actionStatus), PANGO_ELLIPSIZE_END);
    gtk_widget_set_no_show_all(m_action, true);
    gtk_widget_set_no_show_all(m_actionStatus, true);
    gtk_box_pack_start(actions, m_action, false, false, 0);
    gtk_box_pack_start(actions, m_actionStatus, true, true, 0);
    g_signal_connect(m_action, "clicked", G_CALLBACK(+[](GtkButton *, Browser *self) {
      GtkTreeIter iter{};
      if (self->m_details->object(&iter)) self->follow(iter);
    }), this);
    m_adjustment = gtk_scrolled_window_get_vadjustment(scroll);
    g_object_ref(m_adjustment);
    m_pin = gtk_button_new();
    gtk_widget_set_name(m_pin, "zdash-pin");
    m_pinLabel = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(m_pinLabel), 0);
    gtk_container_add(GTK_CONTAINER(m_pin), m_pinLabel);
    gtk_widget_set_halign(m_pin, GTK_ALIGN_FILL);
    gtk_widget_set_valign(m_pin, GTK_ALIGN_START);
    gtk_widget_set_can_focus(m_pin, false);
    gtk_widget_set_no_show_all(m_pin, true);
    atk_object_set_role(gtk_widget_get_accessible(m_pin), ATK_ROLE_REDUNDANT_OBJECT);
    gtk_overlay_add_overlay(overlay, m_pin);
    g_signal_connect(overlay, "get-child-position", G_CALLBACK(+[](
	GtkOverlay *, GtkWidget *widget, GtkAllocation *allocation, Browser *self) -> gboolean {
      if (widget != self->m_pin) return false;
      auto viewport = gtk_widget_get_parent(self->rowsWidget());
      int x = 0;
      int y = 0;
      if (!gtk_widget_translate_coordinates(viewport, GTK_WIDGET(self->m_overlay), 0, 0, &x, &y))
	return false;
      GtkRequisition size{};
      gtk_widget_get_preferred_size(widget, nullptr, &size);
      auto width = gtk_widget_get_allocated_width(viewport);
      allocation->x = x;
      if (auto section = self->m_pinned) {
	int headerX = 0;
	int headerY = 0;
	if (gtk_widget_translate_coordinates(section->header, GTK_WIDGET(self->m_overlay),
	    0, 0, &headerX, &headerY) && headerX > x && headerX < x + width)
	  allocation->x = headerX;
      }
      allocation->y = y + self->m_push;
      allocation->width = x + width - allocation->x;
      allocation->height = size.height;
      return true;
    }), this);
    g_signal_connect(m_pin, "clicked", G_CALLBACK(+[](GtkButton *, Browser *self) {
      if (auto section = self->m_pinned) self->toggle(section);
    }), this);
    g_signal_connect(m_adjustment, "value-changed",
	G_CALLBACK(+[](GtkAdjustment *, Browser *self) { self->pin(); }), this);
    g_signal_connect(m_adjustment, "changed",
	G_CALLBACK(+[](GtkAdjustment *, Browser *self) { self->pin(); }), this);
    g_signal_connect(rows, "style-updated", G_CALLBACK(+[](GtkWidget *, Browser *self) {
      self->palette();
    }), this);
    for (auto signal : {"row-inserted", "row-changed"})
      g_signal_connect(model, signal, G_CALLBACK(+[](
	  GtkTreeModel *, GtkTreePath *path, GtkTreeIter *, Browser *self) {
	self->changed(path);
      }), this);
    g_signal_connect_after(model, "row-deleted", G_CALLBACK(+[](
	GtkTreeModel *, GtkTreePath *path, Browser *self) {
      self->m_retired = true;
      self->changed(path);
    }), this);
    g_signal_connect(overlay, "destroy", G_CALLBACK(+[](GtkWidget *, Browser *self) {
      self->m_overlay = nullptr;
      self->m_pinned = nullptr;
    }), this);
    palette();
  }

  void final() {
    if (!m_model) return;
    g_signal_handlers_disconnect_by_data(m_model, this);
    g_signal_handlers_disconnect_by_data(m_adjustment, this);
    g_object_unref(m_adjustment);
    if (m_overlay) g_signal_handlers_disconnect_by_data(m_overlay, this);
    for (auto section : m_sections) delete section;
    m_sections.length(0);
    m_index.clean();
    if (m_headingAttrs) pango_attr_list_unref(m_headingAttrs);
    m_headingAttrs = nullptr;
    m_model = nullptr;
  }

  void refresh() {
    if (!m_overlay || !m_pending || m_rendering) return;
    m_pending = false;
    m_rendering = true;
    if (m_retired) {
      m_retired = false;
      m_pinned = nullptr;
      for (unsigned i = m_sections.length(); i--;) {
	auto section = m_sections[i];
	if (gtk_tree_row_reference_valid(section->ref)) continue;
	m_sections.splice(i, 1);
	auto key = Model::identity(&section->iter);
	if (m_index.findVal(key) == section) m_index.del(key);
	delete section;
      }
    }
    GtkTreeIter iter{};
    int position = 0;
    if (m_model->iter_children(&iter, nullptr)) do {
      auto section = ensure(iter);
      pack(m_rows, GTK_WIDGET(section->box), position++);
      render(section);
    } while (m_model->iter_next(&iter));
    m_rendering = false;
    actions();
    pin();
  }

  GtkButton *actionButton() const { return GTK_BUTTON(m_action); }
  static bool isZombie(GtkTreeIter &iter) { return zombie(iter); }

  bool select(GtkTreeIter *iter) {
    if (!m_overlay) return false;
    auto path = m_model->get_path(iter);
    auto parentPath = gtk_tree_path_copy(path);
    while (gtk_tree_path_get_depth(parentPath) > 1) {
      gtk_tree_path_up(parentPath);
      GtkTreeIter parent;
      if (m_model->get_iter(&parent, parentPath)) {
	auto section = ensure(parent);
	if (!section->open) {
	  section->open = true;
	  section->dirty = true;
	  markParent(parent);
	}
      }
    }
    gtk_tree_path_free(parentPath);
    m_details->select(path);
    gtk_tree_path_free(path);
    m_pending = true;
    refresh();
    return focus(*iter);
  }

  bool expand(GtkTreeIter *iter, bool open) {
    if (!m_overlay || (!disclosure(*iter) && !m_model->iter_has_child(iter))) return false;
    auto section = ensure(*iter);
    if (section->open != open) {
      if (!open) {
	auto focus = gtk_window_get_focus(GTK_WINDOW(gtk_widget_get_toplevel(rowsWidget())));
	if (focus && gtk_widget_is_ancestor(focus, GTK_WIDGET(section->body))) {
	  if (section->header) gtk_widget_grab_focus(section->header);
	  else m_focusRow = Model::identity(iter);
	}
      }
      section->open = open;
      section->dirty = true;
      markParent(*iter);
      m_pending = true;
      refresh();
    }
    return true;
  }
  bool expanded(GtkTreeIter *iter) const {
    auto section = find(Model::identity(iter));
    return section && section->open;
  }
  GtkWidget *header(GtkTreeIter *iter) const {
    auto section = find(Model::identity(iter));
    return section && section->header && gtk_widget_get_mapped(section->header) ?
      section->header : nullptr;
  }
  GtkTreeView *table(GtkTreeIter *iter) {
    GtkTreeIter parent;
    if (!m_model->iter_parent(&parent, iter)) return nullptr;
    auto section = find(Model::identity(&parent));
    if (!section || !section->open) return nullptr;
    auto key = Model::identity(iter);
    for (auto run : section->runs)
      for (auto &row : run->rows)
	if (Model::identity(&row) == key && gtk_widget_get_mapped(GTK_WIDGET(run->view)))
	  return run->view;
    return nullptr;
  }

private:
  static int rowY(Run *run, unsigned index) {
    auto path = gtk_tree_path_new_from_indices(index, -1);
    GdkRectangle area{};
    gtk_tree_view_get_cell_area(run->view, path, nullptr, &area);
    gtk_tree_path_free(path);
    int y;
    gtk_tree_view_convert_bin_window_to_widget_coords(run->view, 0, area.y, nullptr, &y);
    return y;
  }

  static bool disclosure(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) {
      using T = ZuDecay<decltype(*ptr)>;
      return ZuIsSame<T, App>{} || (!ZuTypeIn<T, RowTypes>{} &&
	!ZuIsSame<T, HeapIDParent>{} && !ZuIsSame<T, HashGroup>{});
    });
  }

  static bool headerHasHealth(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) {
      return bool(ZuTypeIn<ZuDecay<decltype(*ptr)>, RowTypes>{});
    });
  }

  static bool hasInlineTables(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) {
      using T = ZuDecay<decltype(*ptr)>;
      return ZuIsSame<T, HeapParent>{} || ZuIsSame<T, HashTblParent>{};
    });
  }

  static GtkScrolledWindow *enclosingListScroll(GtkWidget *widget) {
    for (auto parent = gtk_widget_get_parent(widget); parent;
	parent = gtk_widget_get_parent(parent))
      if (g_object_get_data(G_OBJECT(parent), "zdash-list-scroll"))
	return GTK_SCROLLED_WINDOW(parent);
    return nullptr;
  }

  GtkWidget *rowsWidget() const { return GTK_WIDGET(m_rows); }

  static void pack(GtkBox *parent, GtkWidget *widget, int index) {
    auto old = gtk_widget_get_parent(widget);
    if (old != GTK_WIDGET(parent)) {
      if (old) gtk_container_remove(GTK_CONTAINER(old), widget);
      gtk_box_pack_start(parent, widget, false, false, 0);
    }
    gtk_box_reorder_child(parent, widget, index);
  }

  Section *find(const void *key) const {
    auto section = m_index.findVal(key);
    return section && gtk_tree_row_reference_valid(section->ref) ? section : nullptr;
  }

  Section *ensure(GtkTreeIter iter) {
    if (auto section = find(Model::identity(&iter))) return section;
    auto path = m_model->get_path(&iter);
    auto ref = gtk_tree_row_reference_new(GTK_TREE_MODEL(m_model), path);
    gtk_tree_path_free(path);
    auto box = GTK_BOX(g_object_ref_sink(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0)));
    auto body = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0));
    auto section = new Section{this, ref, iter, box, body};
    if (disclosure(iter)) {
      section->header = gtk_button_new();
      section->label = gtk_label_new(nullptr);
      gtk_label_set_xalign(GTK_LABEL(section->label), 0);
      gtk_container_add(GTK_CONTAINER(section->header), section->label);
      gtk_box_pack_start(box, section->header, false, false, 0);
      gtk_widget_show_all(section->header);
      g_signal_connect_after(section->header, "size-allocate", G_CALLBACK(+[](
	  GtkWidget *, GtkAllocation *, Section *section) {
	indent(section);
      }), section);
      g_signal_connect(section->header, "clicked", G_CALLBACK(+[](
	  GtkButton *, Section *section) {
	section->browser->toggle(section);
      }), section);
      g_signal_connect(section->header, "key-press-event", G_CALLBACK(+[](
	  GtkWidget *, GdkEventKey *event, Section *section) -> gboolean {
	return section->browser->key(section->iter, event);
      }), section);
      GtkTreeIter parent{};
      section->open = !m_model->iter_parent(&parent, &section->iter);
    } else {
      gtk_widget_set_margin_start(GTK_WIDGET(body), ExpanderWidth + CellPad);
    }
    if (hasInlineTables(iter)) {
      auto horizontal = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new(nullptr, nullptr));
      section->content = GTK_WIDGET(horizontal);
      gtk_scrolled_window_set_policy(horizontal, GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
      gtk_scrolled_window_set_propagate_natural_height(horizontal, true);
      auto layout = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0));
      gtk_container_add(GTK_CONTAINER(horizontal), GTK_WIDGET(layout));
      section->listHeadings = addRun(section, true);
      gtk_box_pack_start(layout, section->listHeadings->scroll, false, false, 0);
      auto scroll = section->listScroll = GTK_SCROLLED_WINDOW(
	gtk_scrolled_window_new(nullptr, nullptr));
      gtk_widget_set_name(GTK_WIDGET(scroll), "zdash-list-scroll");
      g_object_set_data(G_OBJECT(scroll), "zdash-list-scroll", section);
      gtk_scrolled_window_set_policy(scroll, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
      gtk_scrolled_window_set_overlay_scrolling(scroll, false);
      gtk_scrolled_window_set_max_content_height(scroll, TableMaxHeight);
      gtk_scrolled_window_set_propagate_natural_height(scroll, true);
      gtk_container_add(GTK_CONTAINER(scroll), GTK_WIDGET(body));
      gtk_box_pack_start(layout, GTK_WIDGET(scroll), false, false, 0);
      gtk_box_pack_start(box, GTK_WIDGET(horizontal), false, false, 0);
      gtk_widget_show_all(GTK_WIDGET(horizontal));
    } else gtk_box_pack_start(box, GTK_WIDGET(body), false, false, 0);
    gtk_widget_show(GTK_WIDGET(box));
    m_sections << section;
    auto key = Model::identity(&section->iter);
    m_index.del(key);
    m_index.add(key, section);
    return section;
  }

  static void indent(Section *section) {
    if (!headerHasHealth(section->iter)) return;
    auto label = GTK_LABEL(section->label);
    auto layout = gtk_label_get_layout(label);
    constexpr int markStart = sizeof("▸  ") - 1;
    if (pango_layout_get_character_count(layout) <= 3) return;
    PangoRectangle mark{};
    pango_layout_index_to_pos(layout, markStart, &mark);
    int layoutX = 0, layoutY = 0, x = 0, y = 0;
    gtk_label_get_layout_offsets(label, &layoutX, &layoutY);
    GtkAllocation labelArea{};
    gtk_widget_get_allocation(GTK_WIDGET(label), &labelArea);
    auto box = GTK_WIDGET(section->box);
    // Layout offsets for the windowless label use its allocation coordinates.
    if (!gtk_widget_translate_coordinates(GTK_WIDGET(label), box,
	layoutX - labelArea.x + PANGO_PIXELS(mark.x), 0, &x, &y)) return;
    if (gtk_widget_get_direction(box) == GTK_TEXT_DIR_RTL)
      x = gtk_widget_get_allocated_width(box) - x - PANGO_PIXELS(mark.width);
    auto body = GTK_WIDGET(section->body);
    if (x >= 0 && x != gtk_widget_get_margin_start(body))
      gtk_widget_set_margin_start(body, x);
  }

  void toggle(Section *section) { expand(&section->iter, !section->open); }

  void markParent(GtkTreeIter iter) {
    GtkTreeIter parent;
    while (m_model->iter_parent(&parent, &iter)) {
      if (auto section = find(Model::identity(&parent))) section->dirty = true;
      iter = parent;
    }
  }

  void changed(GtkTreePath *path) {
    m_pending = true;
    auto p = gtk_tree_path_copy(path);
    while (gtk_tree_path_get_depth(p)) {
      GtkTreeIter iter{};
      if (m_model->get_iter(&iter, p))
	if (auto section = find(Model::identity(&iter))) section->dirty = true;
      gtk_tree_path_up(p);
    }
    gtk_tree_path_free(p);
  }

  const char *color(unsigned index, bool selected = false) const {
    static const char *const colors[][DBAccent + 1] = {
      {"#808080", "#900000", "#a04c00", "#10a010", "#10a010",
	"#204ca0", "#a020a0", "#208080", "#007064", "#a04c00", "#766400"},
      {"#808080", "#ff1010", "#ff9000", "#40ff40", "#40ff40",
	"#80a0ff", "#ff80ff", "#40ffff", "#5ee1c2", "#ff9000", "#ffff00"}
    };
    return colors[m_dark != selected][index];
  }

  void label(Section *section, GtkWidget *widget) {
    auto &iter = section->iter;
    auto id = value(iter, Identity);
    auto rag = severity(iter);
    auto escaped = g_markup_escape_text(id.text ? id.text.data() : "", id.text.length());
    int type = accent(iter);
    auto mark = headerHasHealth(iter) ? g_strdup_printf(
      "<span foreground=\"%s\">%s</span>  ",
      color(rag), zombie(iter) ? ZombieMark : "●") : nullptr;
    auto markup = g_strdup_printf(
      "%s  %s<span%s%s%s>%s</span>",
      section->open ? "▾" : "▸", mark ? mark : "",
      type ? " foreground=\"" : "", type ? color(type) : "", type ? "\"" : "", escaped);
    gtk_label_set_markup(GTK_LABEL(widget), markup);
    auto title = id.text ? id.text.data() : "";
    auto state = section->open ? "expanded" : "collapsed";
    auto name = mark ? g_strdup_printf("%s, %s, %s", title, healthName(rag), state) :
      g_strdup_printf("%s, %s", title, state);
    atk_object_set_name(gtk_widget_get_accessible(gtk_widget_get_parent(widget)), name);
    g_free(name);
    g_free(markup);
    g_free(mark);
    g_free(escaped);
  }

  void heading(GtkTreeViewColumn *col) {
    auto label = gtk_label_new(gtk_tree_view_column_get_title(col));
    gtk_label_set_attributes(GTK_LABEL(label), m_headingAttrs);
    gtk_widget_show(label);
    gtk_tree_view_column_set_widget(col, label);
  }

  void styleHeadings(GtkTreeView *view) {
    for (int i = 0, n = gtk_tree_view_get_n_columns(view); i < n; ++i) {
      auto col = gtk_tree_view_get_column(view, i);
      auto label = gtk_tree_view_column_get_widget(col);
      gtk_label_set_attributes(GTK_LABEL(label), m_headingAttrs);
    }
  }

  void palette() {
    if (!m_overlay) return;
    auto widget = rowsWidget();
    auto context = gtk_widget_get_style_context(widget);
    GdkRGBA fg{}, bg{};
    gtk_style_context_get_color(context, GTK_STATE_FLAG_NORMAL, &fg);
    if (!m_headingAttrs || !gdk_rgba_equal(&m_headingColor, &fg)) {
      m_headingColor = fg;
      if (m_headingAttrs) pango_attr_list_unref(m_headingAttrs);
      m_headingAttrs = pango_attr_list_new();
      pango_attr_list_insert(m_headingAttrs, pango_attr_foreground_new(
	uint16_t(fg.red * UINT16_MAX + 0.5), uint16_t(fg.green * UINT16_MAX + 0.5),
	uint16_t(fg.blue * UINT16_MAX + 0.5)));
      styleHeadings(m_detailView);
      for (auto section : m_sections)
	section->eachRun([this](Run *run) { styleHeadings(run->view); });
    }
    for (auto current = widget; current && bg.alpha < 1;
	current = gtk_widget_get_parent(current)) {
      GdkRGBA layer{};
      GdkRGBA *css = nullptr;
      gtk_style_context_get(gtk_widget_get_style_context(current),
	GTK_STATE_FLAG_NORMAL, "background-color", &css, nullptr);
      if (css) { layer = *css; gdk_rgba_free(css); }
      auto a = layer.alpha * (1 - bg.alpha);
      bg.red += layer.red * a;
      bg.green += layer.green * a;
      bg.blue += layer.blue * a;
      bg.alpha += a;
    }
    // A native window with transparent layers is composited over its backdrop.
    bg.red += 1 - bg.alpha;
    bg.green += 1 - bg.alpha;
    bg.blue += 1 - bg.alpha;
    auto luminance = [](const GdkRGBA &c) {
      auto linear = [](double x) {
	return x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
      };
      return 0.2126 * linear(c.red) + 0.7152 * linear(c.green) +
	0.0722 * linear(c.blue);
    };
    bool dark = luminance(fg) > luminance(bg);
    if (dark == m_dark) return;
    m_dark = dark;
    for (auto section : m_sections) {
      if (section->label) label(section, section->label);
      for (auto run : section->runs) gtk_widget_queue_draw(GTK_WIDGET(run->view));
    }
    if (m_pinned) label(m_pinned, m_pinLabel);
    gtk_widget_queue_draw(GTK_WIDGET(m_detailView));
  }

  void pin() {
    if (!m_overlay || m_rendering) return;
    int y = int(gtk_adjustment_get_value(m_adjustment));
    Section *active = nullptr;
    int top = INT_MIN, next = INT_MAX;
    for (auto section : m_sections) {
      if (!section->header || !gtk_widget_get_mapped(section->header)) continue;
      int x, pos;
      if (!gtk_widget_translate_coordinates(section->header, rowsWidget(), 0, 0, &x, &pos))
	continue;
      auto end = pos + gtk_widget_get_allocated_height(GTK_WIDGET(section->box));
      if (section->open && pos < y && y < end && top < pos) { active = section; top = pos; }
      if (pos >= y && pos < next) next = pos;
    }
    if (!active) {
      m_pinned = nullptr;
      gtk_widget_hide(m_pin);
      return;
    }
    label(active, m_pinLabel);
    gtk_widget_show(m_pinLabel);
    gtk_widget_show(m_pin);
    auto height = gtk_widget_get_allocated_height(active->header);
    int push = (next != INT_MAX && next - y < height) ? next - y - height : 0;
    if (m_pinned != active || m_push != push) {
      m_push = push;
      m_pinned = active;
      gtk_widget_queue_allocate(GTK_WIDGET(m_overlay));
    }
  }

  void render(Section *section) {
    if (section->label) label(section, section->label);
    if (!section->open) { gtk_widget_hide(section->content); return; }
    gtk_widget_show(section->content);
    if (!section->dirty && section->laidOut) return;
    section->dirty = false;
    section->laidOut = true;
    Rows rows;
    GtkTreeIter iter{};
    if (m_model->iter_children(&iter, &section->iter)) do {
      rows << iter;
    } while (m_model->iter_next(&iter));
    bool headers = !rows.length() || !disclosure(rows[0]);
    if (headers && rows.length() > 1) {
      auto column = section->order;
      auto descending = section->descending;
      ZuSort(rows.data(), rows.length(), [column, descending](
	  GtkTreeIter a, GtkTreeIter b) {
	auto rate = column == Backlog || column == Drain || column == FullRate ||
	  column == CallRate || column == ByteRate;
	auto va = rate && zombie(a) ? Value{} : value(a, column);
	auto vb = rate && zombie(b) ? Value{} : value(b, column);
	auto cmp = va.cmp(vb, descending);
	if (cmp) return cmp;
	// The canonical sibling order uses the full typed identity.
	auto sibling = [](GtkTreeIter &iter) {
	  return reinterpret_cast<Iter *>(&iter)->cdispatch(
	    [](auto, auto ptr) { return ptr->row(); });
	};
	return sibling(a) - sibling(b);
      });
    }
    int position = 0;
    unsigned runs = 0;
    unsigned start = 0;
    for (unsigned i = 0; i < rows.length(); ++i) {
      auto &row = rows[i];
      bool header = disclosure(row);
      if (header && !m_model->iter_has_child(&row)) { start = i + 1; continue; }
      auto child = header ? ensure(row) : find(Model::identity(&row));
      if (!child || (!child->header && !child->open)) continue;
      auto n = i + !child->header;
      if (n > start)
	packRun(section, rows.data() + start, n - start, runs++, position++);
      start = i + 1;
      pack(section->body, GTK_WIDGET(child->box), position++);
      gtk_widget_show(GTK_WIDGET(child->box));
      render(child);
    }
    if (start < rows.length())
      packRun(section, rows.data() + start, rows.length() - start, runs++, position++);
    while (section->runs.length() > runs) {
      auto index = section->runs.length() - 1;
      auto run = section->runs[index];
      gtk_widget_destroy(run->scroll);
      g_object_unref(run->store);
      section->runs.length(index);
      delete run;
    }
    // Keep an open descendant's model while its parent is folded. A closed
    // sibling row contributes no widget to the current reading order.
    auto children = gtk_container_get_children(GTK_CONTAINER(section->body));
    unsigned i = 0;
    for (auto c = children; c; c = c->next)
      if (i++ >= unsigned(position)) gtk_widget_hide(GTK_WIDGET(c->data));
    g_list_free(children);
  }

  void packRun(Section *section, GtkTreeIter *rows, unsigned n, unsigned index, int position) {
    auto run = index < section->runs.length() ? section->runs[index] : addRun(section);
    pack(section->body, run->scroll, position);
    gtk_widget_show(run->scroll);
    // Preserve GTK row identity when a batch only changes sibling order.
    bool same = run->rows.length() == n;
    ZtArray<int, ZtArrayHeapID<"ZDash.Order">> order;
    if (same) {
      using Key = ZuTuple<uintptr_t, int>;
      ZtArray<Key, ZtArrayHeapID<"ZDash.OrderKey">> keys;
      for (unsigned i = 0; i < n; ++i)
	keys << Key{reinterpret_cast<uintptr_t>(Model::identity(&run->rows[i])), int(i)};
      ZuSort(keys.data(), keys.length());
      for (unsigned i = 0; i < n; ++i) {
	auto key = reinterpret_cast<uintptr_t>(Model::identity(&rows[i]));
	auto j = ZuSearchPos(ZuInterSearch<false>(n, [&keys, key](unsigned index) {
	  auto old = keys[index].p<0>();
	  return (key > old) - (key < old);
	}));
	if (j == n || keys[j].p<0>() != key) { same = false; break; }
	order << keys[j].p<1>();
      }
    }
    if (same) {
      bool moved = false;
      for (unsigned i = 0; i < n; ++i) if (unsigned(order[i]) != i) { moved = true; break; }
      if (moved) gtk_list_store_reorder(run->store, order.data());
    } else {
      gtk_list_store_clear(run->store);
      for (unsigned i = 0; i < n; ++i) {
	GtkTreeIter iter;
	gtk_list_store_insert_with_values(run->store, &iter, -1,
	  0, Model::identity(&rows[i]),
	  1, reinterpret_cast<Iter *>(&rows[i])->type(), -1);
      }
    }
    run->rows.length(0);
    for (unsigned i = 0; i < n; ++i) run->rows << rows[i];

    auto selection = gtk_tree_view_get_selection(run->view);
    ::gtk_tree_selection_unselect_all(selection);
    for (unsigned i = 0; i < n; ++i) {
      auto key = Model::identity(&rows[i]);
      if (key != m_details->identity() && key != m_focusRow) continue;

      auto path = gtk_tree_path_new_from_indices(i, -1);
      if (key == m_focusRow) {
	gtk_tree_view_set_cursor(run->view, path, nullptr, false);
	gtk_widget_grab_focus(GTK_WIDGET(run->view));
	m_focusRow = nullptr;
      }
      if (key == m_details->identity())
	::gtk_tree_selection_select_path(selection, path);
      gtk_tree_path_free(path);
    }
    gtk_widget_queue_draw(GTK_WIDGET(run->view));
  }

  static bool hasRowDisclosure(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) {
      using T = ZuDecay<decltype(*ptr)>;
      return bool(ZuTypeIn<T, ZuTypeList<HeapParent, HashTblParent, DBParent, EngineParent>>{});
    });
  }

  static GtkTreeIter modelRow(GtkTreeModel *model, GtkTreeIter *iter) {
    void *key = nullptr;
    unsigned type = 0;
    gtk_tree_model_get(model, iter, 0, &key, 1, &type, -1);
    GtkTreeIter row{};
    Model::initIter(row, type, key);
    return row;
  }

  static bool rowTip(Run *run, int x, int y, GtkTooltip *tip) {
    auto view = run->view;
    int binX, binY;
    gtk_tree_view_convert_widget_to_bin_window_coords(view, x, y, &binX, &binY);
    GtkTreePath *path = nullptr;
    GtkTreeViewColumn *col = nullptr;
    if (binY < 0 || !gtk_tree_view_get_path_at_pos(view, binX, binY,
	&path, &col, nullptr, nullptr)) return false;
    unsigned index = gtk_tree_path_get_indices(path)[0];
    GdkRectangle area{};
    gtk_tree_view_get_cell_area(view, path, col, &area);
    gtk_tree_path_free(path);
    if (index >= run->rows.length()) return false;
    auto &row = run->rows[index];
    auto field = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(col), "zdash-field"));
    if (!hasMark(row, field) || !zombie(row)) return false;
    int start = CellPad;
    if (col == run->expandCol) {
      int offset, width;
      if (!gtk_tree_view_column_cell_get_position(col, run->expander, &offset, &width))
	return false;
      start += offset + width;
    }
    auto widget = GTK_WIDGET(view);
    auto layout = gtk_widget_create_pango_layout(widget, ZombieMark);
    pango_layout_get_pixel_size(layout, &area.width, nullptr);
    g_object_unref(layout);
    gtk_tree_view_convert_bin_window_to_widget_coords(view, area.x + start, area.y,
      &area.x, &area.y);
    if (x < area.x || x >= area.x + area.width || y < area.y || y >= area.y + area.height)
      return false;
    gtk_tooltip_set_tip_area(tip, &area);
    gtk_tooltip_set_text(tip, gettext("Zombie"));
    return true;
  }

  Run *addRun(Section *section, bool headingsOnly = false) {
    auto store = gtk_list_store_new(2, G_TYPE_POINTER, G_TYPE_UINT);
    auto view = GTK_TREE_VIEW(gtk_tree_view_new_with_model(GTK_TREE_MODEL(store)));
    auto scroll = gtk_scrolled_window_new(nullptr, nullptr);
    auto viewport = GTK_SCROLLED_WINDOW(scroll);
    bool inSharedList = headingsOnly || enclosingListScroll(GTK_WIDGET(section->body));
    auto policy = inSharedList ? GTK_POLICY_NEVER : GTK_POLICY_AUTOMATIC;
    gtk_scrolled_window_set_policy(viewport, policy, policy);
    if (inSharedList)
      gtk_scrollable_set_vscroll_policy(GTK_SCROLLABLE(view), GTK_SCROLL_NATURAL);
    gtk_scrolled_window_set_overlay_scrolling(viewport, false);
    if (!inSharedList) gtk_scrolled_window_set_max_content_height(viewport, TableMaxHeight);
    gtk_scrolled_window_set_propagate_natural_height(viewport, true);
    gtk_container_add(GTK_CONTAINER(scroll), GTK_WIDGET(view));
    gtk_widget_show(GTK_WIDGET(view));
    auto run = new Run{section, scroll, view, store};
    if (!headingsOnly) section->runs << run;
    gtk_tree_view_set_enable_search(view, false);
    gtk_tree_view_set_fixed_height_mode(view, true);
    gtk_tree_view_set_headers_visible(view, headingsOnly || !section->listScroll);
    for (auto field : columns(section->iter)) {
      if (!field) continue;
      auto col = gtk_tree_view_column_new();
      gtk_tree_view_column_set_title(col, gettext(Columns[field].label));
      heading(col);
      gtk_tree_view_column_set_alignment(col, Columns[field].numeric ? 1 : 0);
      gtk_tree_view_column_set_clickable(col, true);
      gtk_tree_view_column_set_resizable(col, true);
      gtk_tree_view_column_set_sizing(col, GTK_TREE_VIEW_COLUMN_FIXED);
      auto &width = section->widths[field];
      if (!width) {
	auto title = gtk_tree_view_column_get_title(col);
	auto layout = gtk_widget_create_pango_layout(GTK_WIDGET(view), title);
	int textWidth = 0;
	pango_layout_get_pixel_size(layout, &textWidth, nullptr);
	g_object_unref(layout);
	auto minimum = field == Identity || field == Owner ? 155 : 68;
	width = minimum > 34 + textWidth ? minimum : 34 + textWidth;
      }
      gtk_tree_view_column_set_fixed_width(col, width);
      g_signal_connect(col, "notify::fixed-width", G_CALLBACK(+[](
	  GtkTreeViewColumn *col, GParamSpec *, Section *section) {
	auto field = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(col), "zdash-field"));
	auto width = gtk_tree_view_column_get_fixed_width(col);
	if (!field || section->widths[field] == width) return;
	section->widths[field] = width;
	section->eachRun([field, col, width](Run *run) {
	  auto cols = gtk_tree_view_get_columns(run->view);
	  for (auto item = cols; item; item = item->next) {
	    auto other = GTK_TREE_VIEW_COLUMN(item->data);
	    if (other != col &&
		GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(other), "zdash-field")) == field)
	      gtk_tree_view_column_set_fixed_width(other, width);
	  }
	  g_list_free(cols);
	});
      }), section);
      gtk_tree_view_column_set_sort_indicator(col, section->order == field);
      gtk_tree_view_column_set_sort_order(col,
	section->descending ? GTK_SORT_DESCENDING : GTK_SORT_ASCENDING);
      g_object_set_data(G_OBJECT(col), "zdash-field", GUINT_TO_POINTER(field));
      if (field == Identity && hasRowDisclosure(section->iter)) {
	run->expandCol = col;
	auto expander = run->expander = gtk_cell_renderer_text_new();
	gtk_cell_renderer_set_fixed_size(expander, ExpanderWidth, -1);
	g_object_set(expander, "xalign", 0.5f, nullptr);
	gtk_tree_view_column_pack_start(col, expander, false);
	gtk_tree_view_column_set_cell_data_func(col, expander, [](
	    GtkTreeViewColumn *, GtkCellRenderer *cell, GtkTreeModel *model,
	    GtkTreeIter *iter, gpointer p) {
	  auto self = static_cast<Browser *>(p);
	  auto row = modelRow(model, iter);
	  const char *mark = "";
	  if (self->m_model->iter_has_child(&row))
	    mark = self->expanded(&row) ? "▾" : "▸";
	  g_object_set(cell, "text", mark, nullptr);
	}, this, nullptr);
      }
      auto cell = gtk_cell_renderer_text_new();
      if (field == Identity || field == Partition)
	g_object_set(cell, "xpad", CellPad, nullptr);
      g_object_set(cell, "xalign", Columns[field].numeric ? 1.0f : 0.0f, nullptr);
      gtk_tree_view_column_pack_start(col, cell, true);
      gtk_tree_view_column_set_cell_data_func(col, cell, [](
	  GtkTreeViewColumn *col, GtkCellRenderer *cell, GtkTreeModel *model,
	  GtkTreeIter *iter, gpointer p) {
	auto run = static_cast<Run *>(p);
	auto row = modelRow(model, iter);
	auto field = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(col), "zdash-field"));
	bool selected = (field == Identity || field == Partition || field == Owner) &&
	  gtk_tree_selection_iter_is_selected(gtk_tree_view_get_selection(run->view), iter);
	run->section->browser->draw(cell, row, field, selected);
      }, run, nullptr);
      g_signal_connect(col, "clicked", G_CALLBACK(+[](GtkTreeViewColumn *col, Section *section) {
	auto field = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(col), "zdash-field"));
	section->descending = section->order == field && !section->descending;
	section->order = field;
	section->eachRun([field, section](Run *run) {
	  auto cols = gtk_tree_view_get_columns(run->view);
	  for (auto c = cols; c; c = c->next) {
	    auto other = GTK_TREE_VIEW_COLUMN(c->data);
	    gtk_tree_view_column_set_sort_indicator(other,
	      GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(other), "zdash-field")) == field);
	    gtk_tree_view_column_set_sort_order(other,
	      section->descending ? GTK_SORT_DESCENDING : GTK_SORT_ASCENDING);
	  }
	  g_list_free(cols);
	});
	section->dirty = true;
	auto self = section->browser;
	self->markParent(section->iter);
	self->m_pending = true;
	self->refresh();
      }), section);
      gtk_tree_view_append_column(view, col);
    }
    if (!headingsOnly) {
      gtk_widget_set_has_tooltip(GTK_WIDGET(view), true);
      g_signal_connect(view, "query-tooltip", G_CALLBACK(+[](
	  GtkWidget *, int x, int y, gboolean keyboard, GtkTooltip *tip, Run *run) -> gboolean {
	return !keyboard && rowTip(run, x, y, tip);
      }), run);
    }
    g_signal_connect(view, "cursor-changed", G_CALLBACK(+[](GtkTreeView *view, Run *run) {
      auto self = run->section->browser;
      if (self->m_rendering || self->m_selecting) return;
      if (auto row = cursor(view, run)) self->selectRow(*row, run);
    }), run);
    if (run->expander)
      g_signal_connect(view, "button-press-event", G_CALLBACK(+[](
	  GtkTreeView *view, GdkEventButton *event, Run *run) -> gboolean {
	if (event->button != GDK_BUTTON_PRIMARY ||
	    event->window != gtk_tree_view_get_bin_window(view) ||
	    (event->state & gtk_accelerator_get_default_mod_mask())) return false;
	GtkTreePath *path = nullptr;
	GtkTreeViewColumn *col = nullptr;
	int x = 0;
	if (!gtk_tree_view_get_path_at_pos(view, int(event->x), int(event->y),
	    &path, &col, &x, nullptr)) return false;
	unsigned index = gtk_tree_path_get_indices(path)[0];
	gtk_tree_path_free(path);
	if (col != run->expandCol || index >= run->rows.length()) return false;
	int start = 0;
	int width = 0;
	if (!gtk_tree_view_column_cell_get_position(col, run->expander, &start, &width) ||
	    x < start || x >= start + width) return false;
	auto row = run->rows[index];
	auto self = run->section->browser;
	if (event->type != GDK_BUTTON_PRESS)
	  return self->m_model->iter_has_child(&row);
	return self->expand(&row, !self->expanded(&row));
      }), run);
    g_signal_connect(view, "row-activated", G_CALLBACK(+[](
	GtkTreeView *, GtkTreePath *path, GtkTreeViewColumn *col, Run *run) {
      auto i = unsigned(gtk_tree_path_get_indices(path)[0]);
      if (i >= run->rows.length()) return;
      auto iter = run->rows[i];
      auto self = run->section->browser;
      if (col && GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(col), "zdash-field")) == Owner)
	self->follow(iter);
      else self->expand(&iter, !self->expanded(&iter));
    }), run);
    g_signal_connect(view, "key-press-event", G_CALLBACK(+[](
	GtkTreeView *view, GdkEventKey *event, Run *run) -> gboolean {
      if (auto row = cursor(view, run)) return run->section->browser->key(*row, event);
      return false;
    }), run);
    return run;
  }

  static GtkTreeIter *cursor(GtkTreeView *view, Run *run) {
    GtkTreePath *path = nullptr;
    gtk_tree_view_get_cursor(view, &path, nullptr);
    if (!path) return nullptr;
    auto i = unsigned(gtk_tree_path_get_indices(path)[0]);
    gtk_tree_path_free(path);
    return i < run->rows.length() ? &run->rows[i] : nullptr;
  }

  void selectRow(GtkTreeIter iter, Run *active) {
    auto path = m_model->get_path(&iter);
    m_details->select(path);
    gtk_tree_path_free(path);
    actions();
    for (auto section : m_sections)
      for (auto run : section->runs)
	if (run != active)
	  gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(run->view));
  }

  bool focus(GtkTreeIter iter) {
    if (auto section = find(Model::identity(&iter));
	section && section->header && gtk_widget_get_visible(section->header)) {
      selectRow(iter, nullptr);
      gtk_widget_grab_focus(section->header);
      reveal(section->header);
      return true;
    }
    auto key = Model::identity(&iter);
    GtkTreeIter parent;
    if (!m_model->iter_parent(&parent, &iter)) return false;
    auto section = find(Model::identity(&parent));
    if (!section) return false;
    for (auto run : section->runs)
      for (unsigned i = 0; i < run->rows.length(); ++i) {
	if (Model::identity(&run->rows[i]) != key) continue;
	selectRow(iter, run);
	auto path = gtk_tree_path_new_from_indices(i, -1);
	m_selecting = true;
	gtk_tree_view_set_cursor(run->view, path, nullptr, false);
	m_selecting = false;
	gtk_widget_grab_focus(GTK_WIDGET(run->view));
	gtk_tree_view_scroll_to_cell(run->view, path, nullptr, false, 0, 0);
	if (auto shared = enclosingListScroll(run->scroll)) {
	  auto viewport = gtk_bin_get_child(GTK_BIN(shared));
	  auto adjust = gtk_scrolled_window_get_vadjustment(shared);
	  int x, y;
	  if (gtk_widget_translate_coordinates(GTK_WIDGET(run->view), viewport,
	      0, rowY(run, i), &x, &y)) {
	    auto top = gtk_adjustment_get_value(adjust);
	    auto page = gtk_adjustment_get_page_size(adjust);
	    if (y < 0 || y >= page)
	      gtk_adjustment_set_value(adjust, top + y - page / 2);
	  }
	  reveal(GTK_WIDGET(shared));
	} else reveal(run->scroll);
	gtk_tree_path_free(path);
	return true;
      }
    return false;
  }

  void reveal(GtkWidget *widget) {
    int x, y;
    if (!gtk_widget_translate_coordinates(widget, rowsWidget(), 0, 0, &x, &y)) return;
    auto height = gtk_widget_get_allocated_height(widget);
    auto page = gtk_adjustment_get_page_size(m_adjustment);
    auto top = gtk_adjustment_get_value(m_adjustment);
    int pinHeight = m_pinned ? gtk_widget_get_allocated_height(m_pin) : 0;
    if (y < top + pinHeight) gtk_adjustment_set_value(m_adjustment, y - pinHeight);
    else if (y + height > top + page)
      gtk_adjustment_set_value(m_adjustment, y + height - page);
  }

  bool key(GtkTreeIter iter, GdkEventKey *event) {
    if (event->state & gtk_accelerator_get_default_mod_mask()) return false;
    switch (event->keyval) {
      case GDK_KEY_Right: case GDK_KEY_KP_Right: {
	auto section = find(Model::identity(&iter));
	if (!section || !section->open) expand(&iter, true);
	else if (section->runs.length() && section->runs[0]->rows.length())
	  focus(section->runs[0]->rows[0]);
	else {
	  GtkTreeIter child{};
	  if (m_model->iter_children(&child, &iter)) focus(child);
	}
	return true;
      }
      case GDK_KEY_Left: case GDK_KEY_KP_Left:
	if (expanded(&iter)) expand(&iter, false);
	else {
	  GtkTreeIter parent;
	  if (m_model->iter_parent(&parent, &iter)) focus(parent);
	}
	return true;
      case GDK_KEY_Tab: case GDK_KEY_KP_Tab: {
	int x, start;
	auto focused = gtk_window_get_focus(GTK_WINDOW(gtk_widget_get_toplevel(rowsWidget())));
	if (!focused ||
	    !gtk_widget_translate_coordinates(focused, rowsWidget(), 0, 0, &x, &start))
	  return false;
	Section *next = nullptr;
	int best = INT_MAX;
	for (auto section : m_sections) {
	  if (!section->header || !gtk_widget_get_mapped(section->header))
	    continue;
	  int y;
	  if (gtk_widget_translate_coordinates(section->header, rowsWidget(), 0, 0, &x, &y) &&
	      start < y && y < best) {
	    next = section;
	    best = y;
	  }
	}
	if (!next) return false;
	gtk_widget_grab_focus(next->header);
	reveal(next->header);
	return true;
      }
      default: return false;
    }
  }

  static bool live(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) {
      using T = ZuDecay<decltype(*ptr)>;
      if constexpr (ZuTypeIn<T, RowTypes>{})
	return ptr->item->observed && !ptr->item->zombie;
      return false;
    });
  }

  static const char *action(GtkTreeIter &iter) {
    return reinterpret_cast<Iter *>(&iter)->cdispatch([](auto, auto ptr) -> const char * {
      using T = ZuDecay<decltype(*ptr)>;
      if constexpr (ZuIsSame<T, Queue>{}) return "Open owner";
      if constexpr (ZuIsSame<T, Link>{} || ZuIsSame<T, Engine>{} || ZuIsSame<T, Pool>{})
	return "Open multiplexer";
      if constexpr (ZuIsSame<T, Mx>{}) return "Related queues and engines";
      return nullptr;
    });
  }

  void actions() {
    GtkTreeIter iter{};
    bool valid = m_details->object(&iter);
    auto key = valid ? m_details->identity() : nullptr;
    if (m_actionKey == key) return;
    m_actionKey = key;
    gtk_widget_hide(m_actionStatus);
    if (auto title = valid ? action(iter) : nullptr) {
      auto button = GTK_BUTTON(m_action);
      auto label = gettext(title);
      if (g_strcmp0(gtk_button_get_label(button), label)) {
	gtk_button_set_label(button, label);
	auto child = gtk_bin_get_child(GTK_BIN(button));
	if (GTK_IS_LABEL(child)) gtk_label_set_xalign(GTK_LABEL(child), 0);
      }
      gtk_widget_show(m_action);
    } else gtk_widget_hide(m_action);
  }

  void missing(bool ambiguous = false) {
    gtk_label_set_text(GTK_LABEL(m_actionStatus), gettext(ambiguous ?
      "More than one object matches this owner." :
      "The target has retired or is outside this subscription."));
    gtk_widget_show(m_actionStatus);
  }

  void follow(GtkTreeIter &iter) {
    GtkTreeIter root = iter, parent;
    while (m_model->iter_parent(&parent, &root)) root = parent;
    auto app = reinterpret_cast<Iter *>(&root)->cdispatch([](auto, auto ptr) -> App * {
      if constexpr (ZuIsSame<ZuDecay<decltype(*ptr)>, App>{}) return ptr;
      return nullptr;
    });
    if (!app || !live(root)) { missing(); return; }
    Rows targets;
    auto add = [&targets](auto row) {
      GtkTreeIter iter{};
      new (&iter) Iter{row};
      if (live(iter)) targets << iter;
    };
    auto mx = [app, &add](ZuID id) {
      if (!id) return;
      auto &mxs = app->mxs();
      for (unsigned i = 0; i < mxs.nChildren(); ++i)
	mxs.child(i, [id, &add](auto row) {
	  if (row->item->value.id == id) add(row);
	});
    };
    auto engines = [app](auto fn) {
      auto &engines = app->engines();
      for (unsigned i = 0; i < engines.nChildren(); ++i) engines.child(i, fn);
    };
    bool reverse = false;
    reinterpret_cast<Iter *>(&iter)->cdispatch(
	[app, &add, &mx, &engines, &reverse](auto, auto ptr) {
      using T = ZuDecay<decltype(*ptr)>;
      if constexpr (ZuIsSame<T, Queue>{}) {
	auto &d = ptr->item->value;
	if (d.ownerKind == Ztc::QueueOwnerKind::Multiplexer) mx(d.ownerObjectID);
	else if (d.ownerKind == Ztc::QueueOwnerKind::Link)
	  engines([&d, &add](auto engine) {
	    auto &e = engine->item->value;
	    if (e.linkType != d.ownerProtocol || e.id != d.ownerEngineID) return;
	    for (unsigned i = 0; i < engine->nChildren(); ++i)
	      engine->child(i, [&d, &add](auto row) {
		if (row->item->value.id == d.ownerObjectID) add(row);
	      });
	  });
	else if (d.ownerKind == Ztc::QueueOwnerKind::Pool) {
	  auto &pools = app->pools();
	  for (unsigned i = 0; i < pools.nChildren(); ++i)
	    pools.child(i, [&d, &add](auto row) {
	      auto &p = row->item->value;
	      if (p.type == d.ownerProtocol && p.hubID == d.ownerEngineID &&
		  p.id == d.ownerObjectID) add(row);
	    });
	}
      } else if constexpr (ZuIsSame<T, Engine>{}) {
	mx(ptr->item->value.mxID);
      } else if constexpr (ZuIsSame<T, Link>{} || ZuIsSame<T, Pool>{}) {
	auto &d = ptr->item->value;
	engines([&d, &mx](auto engine) {
	  auto &e = engine->item->value;
	  if (e.linkType == d.type && e.id == d.hubID) mx(e.mxID);
	});
      } else if constexpr (ZuIsSame<T, Mx>{}) {
	reverse = true;
	auto id = ptr->item->value.id;
	engines([id, &add](auto engine) {
	  if (engine->item->value.mxID == id) add(engine);
	});
	auto &queues = app->queues();
	for (unsigned i = 0; i < queues.nChildren(); ++i)
	  queues.child(i, [id, &add, &engines](auto row) {
	    auto &q = row->item->value;
	    if (q.ownerKind == Ztc::QueueOwnerKind::Multiplexer) {
	      if (q.ownerObjectID == id) add(row);
	    } else if (q.ownerKind == Ztc::QueueOwnerKind::Link ||
		q.ownerKind == Ztc::QueueOwnerKind::Pool) {
	      engines([id, &q, row, &add](auto engine) {
		auto &e = engine->item->value;
		if (e.linkType == q.ownerProtocol && e.id == q.ownerEngineID &&
		    e.mxID == id) add(row);
	      });
	    }
	  });
      }
    });
    if (targets.length() == 1) { select(&targets[0]); return; }
    if (!targets.length() || !reverse) { missing(targets.length() > 1); return; }
    auto menu = gtk_menu_new();
    for (auto &target : targets) {
      auto label = value(target, Identity);
      auto item = gtk_menu_item_new_with_label(label.text);
      auto path = m_model->get_path(&target);
      auto ref = gtk_tree_row_reference_new(GTK_TREE_MODEL(m_model), path);
      gtk_tree_path_free(path);
      g_object_set_data_full(G_OBJECT(item), "zdash-target", ref, [](gpointer p) {
	gtk_tree_row_reference_free(static_cast<GtkTreeRowReference *>(p));
      });
      g_signal_connect(item, "activate", G_CALLBACK(+[](GtkMenuItem *item, Browser *self) {
	auto ref = static_cast<GtkTreeRowReference *>(
	  g_object_get_data(G_OBJECT(item), "zdash-target"));
	auto path = gtk_tree_row_reference_get_path(ref);
	GtkTreeIter iter;
	if (path && self->m_model->get_iter(&iter, path) && live(iter)) self->select(&iter);
	else self->missing();
	if (path) gtk_tree_path_free(path);
      }), this);
      gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    g_signal_connect_swapped(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), menu);
    gtk_menu_attach_to_widget(GTK_MENU(menu), m_action, nullptr);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_widget(GTK_MENU(menu), m_action,
      GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, nullptr);
  }

  static bool hasMark(GtkTreeIter &iter, unsigned field) {
    return field == Identity || (field == Partition && !disclosure(iter));
  }

  void draw(GtkCellRenderer *cell, GtkTreeIter iter, unsigned field, bool selected) {
    auto v = value(iter, field);
    v.format(field);
    bool identity = hasMark(iter, field);
    int type = identity ? accent(iter) : field == Owner ? ownerAccent(iter) : 0;
    auto text = v.text ? v.text.data() : "";
    if (!identity && !type) {
      g_object_set(cell, "text", text, "attributes", nullptr, nullptr);
      return;
    }
    auto escaped = g_markup_escape_text(text, v.text.length());
    char *markup;
    if (identity) {
      markup = g_strdup_printf(
	"<span foreground=\"%s\">%s</span>  <span%s%s%s>%s</span>",
	color(severity(iter), selected), zombie(iter) ? ZombieMark : "●",
	type ? " foreground=\"" : "", type ? color(type, selected) : "",
	type ? "\"" : "", escaped);
    } else {
      markup = g_strdup_printf("<span foreground=\"%s\">%s</span>",
	color(type, selected), escaped);
    }
    g_object_set(cell, "markup", markup, nullptr);
    g_free(markup);
    g_free(escaped);
  }

  GtkOverlay *m_overlay = nullptr;
  GtkAdjustment *m_adjustment = nullptr;
  GtkBox *m_rows = nullptr;
  GtkWidget *m_pin = nullptr;
  GtkWidget *m_pinLabel = nullptr;
  GtkWidget *m_action = nullptr;
  GtkWidget *m_actionStatus = nullptr;
  const void *m_actionKey = nullptr;
  Model *m_model = nullptr;
  Details *m_details = nullptr;
  GtkTreeView *m_detailView = nullptr;
  PangoAttrList *m_headingAttrs = nullptr;
  GdkRGBA m_headingColor{};
  Sections m_sections;
  SectionIndex m_index;
  Section *m_pinned = nullptr;
  int m_push = 0;
  const void *m_focusRow = nullptr;
  bool m_pending = true;
  bool m_retired = false;
  bool m_rendering = false;
  bool m_selecting = false;
  bool m_dark = false;
};

} // GtkTree

#endif
