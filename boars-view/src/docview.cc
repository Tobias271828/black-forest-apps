#include "docview.h"

#include <algorithm>

using namespace boarsview;

// ------------------------------------------------------------------ GObject-Gerüst
G_BEGIN_DECLS
#define J_TYPE_DOC_VIEW (j_doc_view_get_type())
G_DECLARE_FINAL_TYPE(JDocView, j_doc_view, J, DOC_VIEW, GtkWidget)
G_END_DECLS

struct _JDocView {
    GtkWidget parent_instance;
    DocView* v;
};

G_DEFINE_TYPE_WITH_CODE(JDocView, j_doc_view, GTK_TYPE_WIDGET, G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, nullptr))

enum { PROP_0, PROP_HADJUSTMENT, PROP_VADJUSTMENT, PROP_HSCROLL_POLICY, PROP_VSCROLL_POLICY };

static void on_adj_value(GtkAdjustment*, gpointer data) {
    DocView* v = (DocView*)data;
    v->queue_draw();
    if (v->pointer_inside && !v->dragging) v->update_hover(v->last_x, v->last_y, true);    // unter dem Zeiger liegt jetzt etwas anderes
    if (v->host) v->host->view_scrolled(v);
}

static void set_adj(DocView* v, GtkAdjustment** slot, GtkAdjustment* adj) {
    if (*slot) {
        g_signal_handlers_disconnect_by_func(*slot, (gpointer)on_adj_value, v);
        g_object_unref(*slot);
    }
    *slot = adj ? (GtkAdjustment*)g_object_ref_sink(adj) : gtk_adjustment_new(0, 0, 0, 0, 0, 0);
    if (!adj) g_object_ref_sink(*slot);
    g_signal_connect(*slot, "value-changed", G_CALLBACK(on_adj_value), v);
    v->configure();
}

static void j_doc_view_set_property(GObject* o, guint id, const GValue* val, GParamSpec* spec) {
    DocView* v = J_DOC_VIEW(o)->v;
    switch (id) {
        case PROP_HADJUSTMENT: set_adj(v, &v->hadj, (GtkAdjustment*)g_value_get_object(val)); break;
        case PROP_VADJUSTMENT: set_adj(v, &v->vadj, (GtkAdjustment*)g_value_get_object(val)); break;
        case PROP_HSCROLL_POLICY: v->hpol = g_value_get_enum(val); break;
        case PROP_VSCROLL_POLICY: v->vpol = g_value_get_enum(val); break;
        default: G_OBJECT_WARN_INVALID_PROPERTY_ID(o, id, spec);
    }
}

static void j_doc_view_get_property(GObject* o, guint id, GValue* val, GParamSpec* spec) {
    DocView* v = J_DOC_VIEW(o)->v;
    switch (id) {
        case PROP_HADJUSTMENT: g_value_set_object(val, v->hadj); break;
        case PROP_VADJUSTMENT: g_value_set_object(val, v->vadj); break;
        case PROP_HSCROLL_POLICY: g_value_set_enum(val, v->hpol); break;
        case PROP_VSCROLL_POLICY: g_value_set_enum(val, v->vpol); break;
        default: G_OBJECT_WARN_INVALID_PROPERTY_ID(o, id, spec);
    }
}

static void j_doc_view_dispose(GObject* o) {
    // Noch offene Menüs/Notiz-Popover hängen als Kinder an der Ansicht
    while (GtkWidget* c = gtk_widget_get_first_child(GTK_WIDGET(o))) gtk_widget_unparent(c);
    G_OBJECT_CLASS(j_doc_view_parent_class)->dispose(o);
}

static void j_doc_view_finalize(GObject* o) {
    DocView* v = J_DOC_VIEW(o)->v;
    if (v->autoscroll) g_source_remove(v->autoscroll);
    if (v->relayout_idle) g_source_remove(v->relayout_idle);
    if (v->cursor_timer) g_source_remove(v->cursor_timer);
    if (v->settle_timer) g_source_remove(v->settle_timer);
    v->clear_num_layouts();
    if (v->hadj) { g_signal_handlers_disconnect_by_func(v->hadj, (gpointer)on_adj_value, v); g_object_unref(v->hadj); }
    if (v->vadj) { g_signal_handlers_disconnect_by_func(v->vadj, (gpointer)on_adj_value, v); g_object_unref(v->vadj); }
    delete v;
    G_OBJECT_CLASS(j_doc_view_parent_class)->finalize(o);
}

static void j_doc_view_snapshot(GtkWidget* w, GtkSnapshot* s) { J_DOC_VIEW(w)->v->snapshot(s); }

static void j_doc_view_size_allocate(GtkWidget* w, int, int, int) {
    DocView* v = J_DOC_VIEW(w)->v;
    for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c))
        if (GTK_IS_POPOVER(c)) gtk_popover_present(GTK_POPOVER(c));
    v->apply_fit();
    if (!v->continuous && v->view_h() != v->laid_h) v->layout();    // die Seite steht mittig: hängt von der Höhe ab
    v->configure();
    if (v->pending.valid && v->view_h() > 0) {
        auto p = v->pending;
        v->pending.valid = false;
        v->scroll_to(p.page, p.y_pt, p.x_pt, p.margin);
    }
}

static void j_doc_view_measure(GtkWidget* w, GtkOrientation o, int, int* min, int* nat, int*, int*) {
    DocView* v = J_DOC_VIEW(w)->v;
    *min = 1;
    *nat = std::max(1, (int)std::min(30000.0, o == GTK_ORIENTATION_HORIZONTAL ? v->content_w : v->total_h));
}

static void j_doc_view_class_init(JDocViewClass* klass) {
    GObjectClass* oc = G_OBJECT_CLASS(klass);
    GtkWidgetClass* wc = GTK_WIDGET_CLASS(klass);
    oc->set_property = j_doc_view_set_property;
    oc->get_property = j_doc_view_get_property;
    oc->finalize = j_doc_view_finalize;
    oc->dispose = j_doc_view_dispose;
    wc->snapshot = j_doc_view_snapshot;
    wc->size_allocate = j_doc_view_size_allocate;
    wc->measure = j_doc_view_measure;
    g_object_class_override_property(oc, PROP_HADJUSTMENT, "hadjustment");
    g_object_class_override_property(oc, PROP_VADJUSTMENT, "vadjustment");
    g_object_class_override_property(oc, PROP_HSCROLL_POLICY, "hscroll-policy");
    g_object_class_override_property(oc, PROP_VSCROLL_POLICY, "vscroll-policy");
    gtk_widget_class_set_css_name(wc, "jdocview");
}

static void j_doc_view_init(JDocView* self) {
    self->v = new DocView;
    self->v->widget = GTK_WIDGET(self);
    gtk_widget_set_focusable(GTK_WIDGET(self), TRUE);
    gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_HIDDEN);
}

// ------------------------------------------------------------------ Layout
static inline int page_dev(double pt, double dpp) { return std::max(1, (int)std::ceil(pt * dpp - 1e-6)); }

static double surface_scale(GtkWidget* w) {
    GtkNative* native = gtk_widget_get_native(w);
    GdkSurface* surf = native ? gtk_native_get_surface(native) : nullptr;
    return surf ? gdk_surface_get_scale(surf) : (double)gtk_widget_get_scale_factor(w);
}

int DocView::row_first(int page) const {
    if (columns < 2) return page;
    return std::max(0, (page + dual_first) / 2 * 2 - dual_first);
}

int DocView::row_last(int page) const {
    if (columns < 2) return page;
    return std::min((int)lw.size() - 1, (page + dual_first) / 2 * 2 + 1 - dual_first);
}

int DocView::step_page(int dir) const {
    int n = (int)lw.size();
    if (n == 0) return 0;
    int cur = std::clamp(current_page(), 0, n - 1);
    int t = dir > 0 ? row_last(cur) + 1 : row_first(cur) - 1;
    return row_first(std::clamp(t, 0, n - 1));
}

void DocView::layout() {
    Document* d = host ? host->doc() : nullptr;
    tops.clear();
    lw.clear();
    lh.clear();
    xc.clear();
    content_w = total_h = 0;
    sf = surface_scale(widget);
    if (sf <= 0) sf = 1;
    zq = std::clamp((int)std::lround(scale * sf * 1000), 50, 64000);
    laid_h = view_h();
    clear_num_layouts();
    if (!d) return;
    double dpp = zq / 1000.0;
    int n = d->n;
    tops.resize(n);
    lw.resize(n);
    lh.resize(n);
    xc.resize(n);
    for (int i = 0; i < n; i++) {
        Size s = d->size(i);
        lw[i] = page_dev(s.w, dpp) / sf;
        lh[i] = page_dev(s.h, dpp) / sf;
    }
    base = std::clamp(base, 0, std::max(0, n - 1));
    double gap = columns == 2 ? std::max(2.0, pad * 0.4) : 0;
    int shown = row_first(base);            // nicht fortlaufend: nur diese Zeile ist zu sehen
    double y = pad, maxw = 0, shown_h = 0;
    if (!continuous && n > 0) {             // die gezeigte Zeile steht mittig, wenn sie kleiner als die Ansicht ist
        for (int i = shown; i <= row_last(shown); i++) shown_h = std::max(shown_h, lh[i]);
        y = std::max(pad, (view_h() - shown_h) / 2);
    }
    for (int a = 0; a < n;) {
        int b = row_last(a);
        double roww = (b > a ? gap : 0), rowh = 0;
        for (int i = a; i <= b; i++) {
            roww += lw[i];
            rowh = std::max(rowh, lh[i]);
        }
        if (continuous || a == shown) {
            double x = -roww / 2;
            for (int i = a; i <= b; i++) {
                tops[i] = y;
                xc[i] = x;
                x += lw[i] + gap;
            }
            y += rowh + pad;
            maxw = std::max(maxw, roww);
        } else {
            for (int i = a; i <= b; i++) {
                tops[i] = a < shown ? -1e7 : 1e7;
                xc[i] = -lw[i] / 2;
            }
        }
        a = b + 1;
    }
    total_h = continuous ? y : shown_h + 2 * pad;
    content_w = maxw + 2 * pad;
}

void DocView::clear_num_layouts() {
    for (auto& [n, pl] : num_layouts) g_object_unref(pl);
    num_layouts.clear();
}

void DocView::set_layout(int cols, int first, bool cont) {
    int page = 0;
    double y_pt = 0;
    position(page, y_pt);
    if (!tops.empty()) page = current_page();
    columns = cols == 2 ? 2 : 1;
    dual_first = first ? 1 : 0;
    continuous = cont;
    base = page;
    layout();
    apply_fit();
    layout();
    configure();
    scroll_to(page, 0, NAN, pad);
    if (widget) gtk_widget_queue_resize(widget);
    if (host) host->view_scrolled(this);
}

bool DocView::flip(int dir) {
    int n = (int)lw.size();
    if (continuous || n == 0) return false;
    int t = dir > 0 ? row_last(base) + 1 : row_first(base) - 1;
    if (t < 0 || t >= n) return false;
    base = t;
    last_flip = g_get_monotonic_time();
    layout();
    configure();
    if (fit == FIT_PAGE) apply_fit();       // die neue Seite kann ein anderes Format haben
    if (vadj) {
        g_signal_handlers_block_by_func(vadj, (gpointer)on_adj_value, this);
        gtk_adjustment_set_value(vadj, dir > 0 ? 0 : std::max(0.0, gtk_adjustment_get_upper(vadj) - gtk_adjustment_get_page_size(vadj)));
        g_signal_handlers_unblock_by_func(vadj, (gpointer)on_adj_value, this);
    }
    if (pointer_inside && !dragging) update_hover(last_x, last_y, true);
    queue_draw();
    if (host) host->view_scrolled(this);
    return true;
}

void DocView::configure() {
    if (!hadj || !vadj || !widget) return;
    double W = view_w(), H = view_h();
    double cw = std::max(content_w, W), ch = std::max(total_h, H);
    g_signal_handlers_block_by_func(hadj, (gpointer)on_adj_value, this);
    g_signal_handlers_block_by_func(vadj, (gpointer)on_adj_value, this);
    // Ist die Seite breiter als die Ansicht, bleibt sie mittig, solange man nicht selbst zur Seite scrollt
    double hx = gtk_adjustment_get_value(hadj), center = std::max(0.0, (cw - W) / 2);
    if (std::abs(hx - h_center) < 1.5) hx = center;
    h_center = center;
    gtk_adjustment_configure(hadj, std::clamp(hx, 0.0, std::max(0.0, cw - W)), 0, cw, 48, W * 0.9, W);
    gtk_adjustment_configure(vadj, std::clamp(gtk_adjustment_get_value(vadj), 0.0, std::max(0.0, ch - H)), 0, ch, 48, H * 0.9, H);
    g_signal_handlers_unblock_by_func(hadj, (gpointer)on_adj_value, this);
    g_signal_handlers_unblock_by_func(vadj, (gpointer)on_adj_value, this);
    queue_draw();
}

// Links und Anmerkungen einer Seite. Der Seiten-Cache des Dokuments ist begrenzt und wird von allen
// Ansichten geteilt (die Miniaturleiste blättert ihn schnell durch); was diese Ansicht gerade zeigt,
// hält sie deshalb selbst fest.
std::shared_ptr<PageData> DocView::page_data(int i) {
    Document* d = host ? host->doc() : nullptr;
    if (!d || i < 0 || i >= d->n) return nullptr;
    if (auto pd = d->peek(i)) return pd;
    auto it = held.find(i);
    if (it != held.end() && it->second->ver == d->version(i)) return it->second;
    return nullptr;
}

void DocView::document_changed(bool keep_scroll) {
    held.clear();
    double keep_v = vadj ? gtk_adjustment_get_value(vadj) : 0, keep_h = hadj ? gtk_adjustment_get_value(hadj) : 0;
    int keep_base = base;
    sel_anchor = sel_head = SelPos{};
    hover_page = hover_link = -1;
    pending.valid = false;
    base = 0;
    Document* nd = host ? host->doc() : nullptr;
    if (keep_scroll && nd && keep_base < nd->n) base = keep_base;      // Seite-für-Seite: dieselbe Seite
    layout();
    apply_fit();
    // (beim Neuladen nichts anfassen, was gleich bleibt: jede Änderung blendet die Rollbalken ein)
    if (!keep_scroll) {
        if (vadj) gtk_adjustment_set_value(vadj, 0);
        if (hadj) gtk_adjustment_set_value(hadj, 0);
    }
    configure();
    if (keep_scroll) {
        if (vadj && gtk_adjustment_get_value(vadj) != keep_v) gtk_adjustment_set_value(vadj, keep_v);
        if (hadj && gtk_adjustment_get_value(hadj) != keep_h) gtk_adjustment_set_value(hadj, keep_h);
    }
    gtk_widget_queue_resize(widget);
}

void DocView::refresh() {
    sel_cache.clear();
    queue_draw();
}

void DocView::set_scale(double s, double ax, double ay) {
    s = std::clamp(s, 0.15, 12.0);
    int page = 0;
    float px = 0, py = 0;
    bool have = !tops.empty() && locate(ax, ay, page, px, py, true);
    scale = s;
    gint64 now = g_get_monotonic_time();
    zoom_burst = now - zoom_time < 150000;      // zweiter Schritt kurz hintereinander: Geste läuft
    zoom_time = now;
    layout();
    configure();
    if (hadj && vadj) {
        g_signal_handlers_block_by_func(hadj, (gpointer)on_adj_value, this);
        g_signal_handlers_block_by_func(vadj, (gpointer)on_adj_value, this);
    }
    if (have && hadj && vadj) {
        Size sz = host->doc()->size(page);
        double W = view_w(), H = view_h();
        double cw = std::max(content_w, W), ch = std::max(total_h, H);
        double vy = tops[page] + py * (lh[page] / sz.h) - ay;
        double hx = cw / 2 + xc[page] + px * (lw[page] / sz.w) - ax;
        gtk_adjustment_set_value(vadj, std::clamp(vy, 0.0, std::max(0.0, ch - H)));
        gtk_adjustment_set_value(hadj, std::clamp(hx, 0.0, std::max(0.0, cw - W)));
    }
    if (hadj && vadj) {
        g_signal_handlers_unblock_by_func(hadj, (gpointer)on_adj_value, this);
        g_signal_handlers_unblock_by_func(vadj, (gpointer)on_adj_value, this);
    }
    if (pointer_inside && !dragging) update_hover(last_x, last_y, true);
    gtk_widget_queue_resize(widget);
    queue_draw();
    if (host) host->view_scrolled(this);
}

void DocView::set_fit(int mode) {
    fit = mode;
    apply_fit();
}

void DocView::apply_fit() {
    Document* d = host ? host->doc() : nullptr;
    if (!d || fit == FIT_NONE || view_w() <= 2 * pad + 20) {
        if (d && std::abs(surface_scale(widget) - sf) > 1e-6) {    // Bildschirm mit anderer Skalierung
            int page;
            double y_pt;
            position(page, y_pt);
            layout();
            configure();
            scroll_to(page, y_pt);
        }
        return;
    }
    double maxw = 1, maxh = 1;
    int cur = current_page();
    for (auto& s : d->sizes) maxw = std::max(maxw, (double)s.w);
    cur = std::clamp(cur, 0, d->n - 1);
    for (int i = row_first(cur); i <= row_last(cur) && i < d->n; i++) maxh = std::max(maxh, (double)d->size(i).h);
    double s = (view_w() - 2 * pad) / maxw;
    if (columns == 2) s = (view_w() - 2 * pad - std::max(2.0, pad * 0.4)) / (2 * maxw);
    if (fit == FIT_PAGE) s = std::min(s, (view_h() - 2 * pad) / maxh);
    if (thumbs) s = std::min(s, 170.0 / maxw);
    s = std::clamp(s, 0.15, 12.0);
    if (std::abs(s - scale) < 1e-4 && std::abs(surface_scale(widget) - sf) < 1e-6) return;
    int page;
    double y_pt;
    position(page, y_pt);
    scale = s;
    layout();
    configure();
    if (!pending.valid) scroll_to(page, y_pt);
    if (host) host->view_scrolled(this);
}

int DocView::page_at(double cy) const {
    if (tops.empty()) return 0;
    int i = (int)(std::upper_bound(tops.begin(), tops.end(), cy) - tops.begin()) - 1;
    i = std::clamp(i, 0, (int)tops.size() - 1);
    if (!continuous) i = std::clamp(i, row_first(base), row_last(base));
    return row_first(i);
}

double DocView::page_x(int i) const {
    double W = view_w();
    double cw = std::max(content_w, W);
    return cw / 2 + xc[i] - (hadj ? gtk_adjustment_get_value(hadj) : 0);
}

bool DocView::locate(double x, double y, int& page, float& px, float& py, bool clamp) const {
    if (tops.empty() || !host || !host->doc()) return false;
    double cy = y + (vadj ? gtk_adjustment_get_value(vadj) : 0);
    page = page_at(cy);
    for (int p = page + 1; p <= row_last(page); p++)       // Doppelseite: die Seite unter x
        if (x >= page_x(p) - 1) page = p;
    Size s = host->doc()->size(page);
    double ly = cy - tops[page], lx = x - page_x(page);
    if (!clamp && (ly < 0 || ly > lh[page] || lx < 0 || lx > lw[page])) return false;
    px = (float)(lx * s.w / lw[page]);
    py = (float)(ly * s.h / lh[page]);
    return true;
}

void DocView::position(int& page, double& y_pt) const {
    page = 0;
    y_pt = 0;
    if (tops.empty() || !host || !host->doc()) return;
    double vy = vadj ? gtk_adjustment_get_value(vadj) : 0;
    page = page_at(vy);
    y_pt = std::max(0.0, (vy - tops[page]) * host->doc()->size(page).h / lh[page]);
}

int DocView::current_page() const {
    if (tops.empty()) return 0;
    double vy = vadj ? gtk_adjustment_get_value(vadj) : 0;
    double H = view_h();
    int first = page_at(vy), best = first;
    double best_vis = -1;
    for (int i = first; i < (int)tops.size() && tops[i] < vy + H; i++) {
        double vis = std::min(tops[i] + lh[i], vy + H) - std::max(tops[i], vy);
        if (vis > best_vis + 1) { best_vis = vis; best = i; }
    }
    return best;
}

void DocView::scroll_to(int page, double y_pt, double x_pt, double margin) {
    if (tops.empty() || !host || !host->doc()) return;
    page = std::clamp(page, 0, (int)tops.size() - 1);
    bool switched = false;
    if (!continuous && row_first(page) != row_first(base)) {    // andere Zeile zeigen
        base = page;
        layout();
        configure();
        switched = true;
    }
    if (view_h() <= 1 || !vadj) {
        if (switched && host) host->view_scrolled(this);       // noch nicht angezeigt: nach dem ersten Layout nachholen
        pending.valid = true;
        pending.page = page;
        pending.y_pt = y_pt;
        pending.x_pt = x_pt;
        pending.margin = margin;
        return;
    }
    Size s = host->doc()->size(page);
    double W = view_w(), H = view_h();
    double cw = std::max(content_w, W), ch = std::max(total_h, H);
    double vy = tops[page] + y_pt * lh[page] / s.h - margin;
    gtk_adjustment_set_value(vadj, std::clamp(vy, 0.0, std::max(0.0, ch - H)));
    if (std::isfinite(x_pt) && cw > W) {
        double hx = cw / 2 + xc[page] + x_pt * lw[page] / s.w - 40;
        gtk_adjustment_set_value(hadj, std::clamp(hx, 0.0, cw - W));
    }
    queue_draw();
    if (switched && host) host->view_scrolled(this);
}

void DocView::scroll_by(double dx, double dy) {
    if (!continuous && vadj && dy) {        // am Rand der Seite: weiterblättern
        double v = gtk_adjustment_get_value(vadj);
        double hi = gtk_adjustment_get_upper(vadj) - gtk_adjustment_get_page_size(vadj);
        if (dy > 0 && v >= hi - 0.5) { flip(1); return; }
        if (dy < 0 && v <= 0.5) { flip(-1); return; }
    }
    if (vadj && dy) gtk_adjustment_set_value(vadj, gtk_adjustment_get_value(vadj) + dy);
    if (hadj && dx) gtk_adjustment_set_value(hadj, gtk_adjustment_get_value(hadj) + dx);
}

// ------------------------------------------------------------------ Zeichnen
static graphene_rect_t grect(double x, double y, double w, double h) {
    graphene_rect_t r;
    graphene_rect_init(&r, (float)x, (float)y, (float)w, (float)h);
    return r;
}

void DocView::snapshot(GtkSnapshot* s) {
    double W = view_w(), H = view_h();
    bool dark_ui = host && host->dark_ui();
    GdkRGBA bg = dark_ui ? GdkRGBA{0.115f, 0.115f, 0.125f, 1} : GdkRGBA{0.915f, 0.915f, 0.925f, 1};
    if (present) bg = GdkRGBA{0, 0, 0, 1};
    graphene_rect_t full = grect(0, 0, W, H);
    gtk_snapshot_append_color(s, &bg, &full);
    Document* d = host ? host->doc() : nullptr;
    Renderer* rd = host ? host->renderer() : nullptr;
    if (!d || !rd || tops.empty() || (int)tops.size() != d->n) return;
    if (std::abs(surface_scale(widget) - sf) > 1e-6 && !relayout_idle) {
        relayout_idle = g_idle_add([](gpointer data) -> gboolean {
            DocView* v = (DocView*)data;
            v->relayout_idle = 0;
            v->apply_fit();
            return G_SOURCE_REMOVE;
        }, this);
    }
    double vy = vadj ? gtk_adjustment_get_value(vadj) : 0;
    bool dark = !present && host->dark_pages();
    double dpp = zq / 1000.0;
    auto snap = [&](double v) { return std::round(v * sf) / sf; };
    GdkRGBA paper = dark ? GdkRGBA{0.118f, 0.118f, 0.118f, 1} : GdkRGBA{1, 1, 1, 1};
    GdkRGBA shadow = {0, 0, 0, dark_ui ? 0.55f : 0.22f};
    std::vector<Want> wants;
    std::vector<CachedTile> fb;
    int base_prio = thumbs ? 50 : owner ? 0 : 10;
    int n = d->n;
    int first = page_at(vy);

    gtk_snapshot_push_clip(s, &full);
    std::unordered_map<int, std::shared_ptr<PageData>> shown;      // wird zu held: die Seiten dieses Bilds
    visible_keys.clear();
    for (int i = first; i < n && tops[i] < vy + H; i++) {
        if (auto pd = page_data(i)) shown[i] = std::move(pd);
        Size sz = d->size(i);
        double X = snap(page_x(i)), Y = snap(tops[i] - vy);
        graphene_rect_t pr = grect(X, Y, lw[i], lh[i]);
        GskRoundedRect rr;
        gsk_rounded_rect_init_from_rect(&rr, &pr, 0);
        if (!present) gtk_snapshot_append_outset_shadow(s, &rr, &shadow, 0, 1, 0, 6);
        gtk_snapshot_append_color(s, &paper, &pr);

        int pw = page_dev(sz.w, dpp), ph = page_dev(sz.h, dpp);
        int vx0 = std::max(0, (int)std::floor(-X * sf)), vx1 = std::min(pw, (int)std::ceil((W - X) * sf));
        int vy0 = std::max(0, (int)std::floor(-Y * sf)), vy1 = std::min(ph, (int)std::ceil((H - Y) * sf));
        if (vx1 > vx0 && vy1 > vy0) {
            TileKey key{i, d->version(i), zq, 0, 0, dark};
            struct Have { GdkTexture* tex; int tx, ty; };
            std::vector<Have> have;
            bool missing = false;
            for (int ty = vy0 / TILE_H; ty <= (vy1 - 1) / TILE_H; ty++)
                for (int tx = vx0 / TILE_W; tx <= (vx1 - 1) / TILE_W; tx++) {
                    key.tx = tx;
                    key.ty = ty;
                    visible_keys.push_back(key);
                    if (GdkTexture* tex = rd->get(key)) {
                        have.push_back({tex, tx, ty});
                    } else {
                        missing = true;
                        wants.push_back(Want{key, base_prio + (int)wants.size() % 8});
                    }
                }
            if (missing) {      // Platzhalter: dieselbe Seite in der vorigen Zoomstufe/Fassung
                fb.clear();
                rd->fallback(i, key, fb);
                gtk_snapshot_push_clip(s, &pr);
                for (auto& t : fb) {
                    int x, y, w, h;
                    Renderer::tile_rect(sz, t.key.zq, t.key.tx, t.key.ty, x, y, w, h);
                    // nach dem Neuladen kann die Seite ein anderes Format haben: nicht verzerren
                    w = gdk_texture_get_width(t.tex);
                    h = gdk_texture_get_height(t.tex);
                    double f = dpp / (t.key.zq / 1000.0) / sf;
                    if (Y + (y + h) * f < 0 || Y + y * f > H || X + (x + w) * f < 0 || X + x * f > W) continue;
                    graphene_rect_t tr = grect(X + x * f, Y + y * f, w * f, h * f);
                    gtk_snapshot_append_scaled_texture(s, t.tex, GSK_SCALING_FILTER_LINEAR, &tr);
                }
                gtk_snapshot_pop(s);
            }
            for (auto& t : have) {
                int x, y, w, h;
                Renderer::tile_rect(sz, zq, t.tx, t.ty, x, y, w, h);
                graphene_rect_t tr = grect(X + x / sf, Y + y / sf, w / sf, h / sf);
                gtk_snapshot_append_texture(s, t.tex, &tr);
            }
        }

        double kx = lw[i] / sz.w, ky = lh[i] / sz.h;
        auto fill = [&](const Rect& r, const GdkRGBA& c) {
            if (Y + r.y1 * ky < 0 || Y + r.y0 * ky > H || X + r.x1 * kx < 0 || X + r.x0 * kx > W) return;   // nicht im Bild
            graphene_rect_t gr = grect(X + r.x0 * kx, Y + r.y0 * ky, r.w() * kx, r.h() * ky);
            gtk_snapshot_append_color(s, &c, &gr);
        };
        if (!thumbs && !present && host->show_links()) {    // Links: zarte Tönung und Unterstreichung
            if (auto pd = page_data(i))
                for (auto& l : pd->links) {
                    GdkRGBA c = l.external ? (dark ? GdkRGBA{0.35f, 0.85f, 0.65f, 1} : GdkRGBA{0.0f, 0.50f, 0.36f, 1})
                                           : (dark ? GdkRGBA{0.45f, 0.68f, 1.0f, 1} : GdkRGBA{0.10f, 0.36f, 0.85f, 1});
                    GdkRGBA tint = c, line = c;
                    tint.alpha = dark ? 0.13f : 0.09f;
                    line.alpha = 0.55f;
                    fill(l.r, tint);
                    double lh_px = std::max(1.0, std::round(sf)) / sf;
                    graphene_rect_t ur = grect(X + l.r.x0 * kx, snap(Y + l.r.y1 * ky) - lh_px, l.r.w() * kx, lh_px);
                    gtk_snapshot_append_color(s, &line, &ur);
                }
        }
        if (hover_page == i && hover_link >= 0) {
            if (auto pd = page_data(i))
                if (hover_link < (int)pd->links.size()) fill(pd->links[hover_link].r, GdkRGBA{0.2f, 0.5f, 1.0f, 0.20f});
        }
        if (has_selection()) {
            GdkRGBA c = {0.2f, 0.45f, 0.95f, dark ? 0.45f : 0.33f};
            for (auto& r : selection_rects(i)) fill(r, c);
        }
        if (auto* hits = host->search_rects(i)) {
            int cur = host->current_hit();
            for (auto& h : *hits)
                fill(h.r, h.hit == cur ? GdkRGBA{1.0f, 0.45f, 0.0f, 0.55f} : GdkRGBA{1.0f, 0.85f, 0.0f, dark ? 0.35f : 0.42f});
        }
        if (thumbs && edit_mode && host->page_selected(i)) {    // ausgewählt (Seiten bearbeiten)
            GdkRGBA tint = {0.21f, 0.52f, 0.89f, 0.28f}, acc = {0.21f, 0.52f, 0.89f, 1};
            gtk_snapshot_append_color(s, &tint, &pr);
            graphene_rect_t br = grect(X - 5, Y - 5, lw[i] + 10, lh[i] + 10);
            GskRoundedRect brr;
            gsk_rounded_rect_init_from_rect(&brr, &br, 4);
            float bw[4] = {2, 2, 2, 2};
            GdkRGBA bc[4] = {acc, acc, acc, acc};
            gtk_snapshot_append_border(s, &brr, bw, bc);
        }
        if (thumbs && drop_at >= 0 && (drop_at == i || (drop_at == n && i == n - 1))) {     // Einfügestelle beim Ziehen
            GdkRGBA acc = {0.90f, 0.38f, 0.0f, 1};
            double ly = drop_at == i ? Y - 6 : Y + lh[i] + 3;
            graphene_rect_t line = grect(X - 8, ly, lw[i] + 16, 3);
            gtk_snapshot_append_color(s, &acc, &line);
        }
        if (thumbs) {       // Seitenzahl und Rahmen um die aktuelle Seite
            if (i == mark_page) {
                GdkRGBA acc = {0.21f, 0.52f, 0.89f, 1};
                graphene_rect_t br = grect(X - 3, Y - 3, lw[i] + 6, lh[i] + 6);
                GskRoundedRect brr;
                gsk_rounded_rect_init_from_rect(&brr, &br, 3);
                float bw[4] = {3, 3, 3, 3};
                GdkRGBA bc[4] = {acc, acc, acc, acc};
                gtk_snapshot_append_border(s, &brr, bw, bc);
            }
            PangoLayout*& pl = num_layouts[i];
            if (!pl) {
                char num[16];
                g_snprintf(num, sizeof num, "%d", i + 1);
                pl = gtk_widget_create_pango_layout(widget, num);
                PangoAttrList* al = pango_attr_list_new();
                pango_attr_list_insert(al, pango_attr_scale_new(0.82));
                pango_layout_set_attributes(pl, al);
                pango_attr_list_unref(al);
            }
            int tw, th;
            pango_layout_get_pixel_size(pl, &tw, &th);
            double bx = X + (lw[i] - tw) / 2 - 7, by = Y + lh[i] - th - 8;
            graphene_rect_t lr = grect(bx, by, tw + 14, th + 4);
            GskRoundedRect lrr;
            gsk_rounded_rect_init_from_rect(&lrr, &lr, (float)(th + 4) / 2);
            gtk_snapshot_push_rounded_clip(s, &lrr);
            GdkRGBA lb = i == mark_page ? GdkRGBA{0.21f, 0.52f, 0.89f, 0.95f} : GdkRGBA{0, 0, 0, 0.55f};
            gtk_snapshot_append_color(s, &lb, &lr);
            gtk_snapshot_pop(s);
            gtk_snapshot_save(s);
            graphene_point_t tp = GRAPHENE_POINT_INIT((float)(bx + 7), (float)(by + 2));
            gtk_snapshot_translate(s, &tp);
            GdkRGBA white = {1, 1, 1, 1};
            gtk_snapshot_append_layout(s, pl, &white);
            gtk_snapshot_restore(s);
        }
        if (has_marker && marker_page == i) {       // Zielmarke in der Vorschau
            double mx = X + (std::isfinite(marker_x) ? std::max(12.0, marker_x * kx) : 14.0), my = Y + marker_y * ky;
            GskPathBuilder* b = gsk_path_builder_new();
            gsk_path_builder_move_to(b, (float)(mx - 12), (float)(my + 1));
            gsk_path_builder_line_to(b, (float)(mx - 3), (float)(my + 7));
            gsk_path_builder_line_to(b, (float)(mx - 12), (float)(my + 13));
            gsk_path_builder_close(b);
            GskPath* path = gsk_path_builder_free_to_path(b);
            GdkRGBA red = {0.9f, 0.1f, 0.1f, 0.85f};
            gtk_snapshot_append_fill(s, path, GSK_FILL_RULE_WINDING, &red);
            gsk_path_unref(path);
        }
    }
    gtk_snapshot_pop(s);

    // Vorausrendern: was beim Weiterblättern als Nächstes sichtbar wird (eine Ansichtshöhe nach
    // unten, eine halbe nach oben); mit niedrigerer Dringlichkeit.
    auto prefetch = [&](double y0, double y1, int prio) {
        if (y1 <= y0) return;
        for (int i = page_at(y0); i < n && tops[i] < y1 && wants.size() < 96; i++) {
            Size sz = d->size(i);
            int pw = page_dev(sz.w, dpp), ph = page_dev(sz.h, dpp);
            double X = page_x(i);
            int vx0 = std::max(0, (int)std::floor(-X * sf)), vx1 = std::min(pw, (int)std::ceil((W - X) * sf));
            int ty0 = std::max(0, (int)std::floor((y0 - tops[i]) * sf)), ty1 = std::min(ph, (int)std::ceil((y1 - tops[i]) * sf));
            if (vx1 <= vx0 || ty1 <= ty0) continue;
            TileKey key{i, d->version(i), zq, 0, 0, dark};
            for (int ty = ty0 / TILE_H; ty <= (ty1 - 1) / TILE_H; ty++)
                for (int tx = vx0 / TILE_W; tx <= (vx1 - 1) / TILE_W; tx++) {
                    key.tx = tx;
                    key.ty = ty;
                    if (!rd->get(key)) wants.push_back(Want{key, prio + (int)wants.size()});
                }
        }
    };
    // Während einer Zoomgeste (Touchpad, Strg+Mausrad in Folge) entstünde für jede Zwischenstufe ein
    // voller Satz Kacheln, der sofort veraltet. Solange zeigen die Platzhalter das Bild; gerendert
    // wird, sobald die Geste kurz ruht.
    held = std::move(shown);
    bool settling = zoom_burst && g_get_monotonic_time() - zoom_time < 70000;
    if (settling) {
        wants.clear();
        if (!settle_timer)
            settle_timer = g_timeout_add(75, [](gpointer data) -> gboolean {
                DocView* v = (DocView*)data;
                v->settle_timer = 0;
                v->queue_draw();
                return G_SOURCE_REMOVE;
            }, this);
    } else {
        prefetch(vy + H, std::min(total_h, vy + H * (owner ? 1.5 : 2.0)), 100);
        prefetch(std::max(0.0, vy - H * 0.5), vy, 300);
    }
    if (!continuous && !settling) {      // die Nachbarseiten vorab rendern, damit Blättern sofort ein Bild zeigt
        int nb[2] = {row_last(base) + 1, row_first(base) - 1};
        for (int k = 0; k < 2; k++) {
            if (nb[k] < 0 || nb[k] >= n) continue;
            for (int i = row_first(nb[k]); i <= row_last(nb[k]) && wants.size() < 160; i++) {
                Size sz = d->size(i);
                int pw = page_dev(sz.w, dpp), ph = page_dev(sz.h, dpp);
                TileKey key{i, d->version(i), zq, 0, 0, dark};
                int ny = std::min((ph - 1) / TILE_H, (int)(H * sf * 1.2) / TILE_H);
                for (int ty = 0; ty <= ny; ty++)
                    for (int tx = 0; tx <= (pw - 1) / TILE_W && tx < 8; tx++) {
                        key.tx = tx;
                        key.ty = ty;
                        if (!rd->get(key)) wants.push_back(Want{key, 120 + k * 60 + (int)wants.size()});
                    }
            }
        }
    }
    rd->set_wanted(this, std::move(wants));

    if (!owner && !thumbs)
        if (SearchIndex* ix = host->index()) {
            int last = row_last(page_at(vy + H));
            if (first != prio_first || last != prio_last) ix->prioritize(prio_first = first, prio_last = last);
        }
}

// ------------------------------------------------------------------ Auswahl
void DocView::selection_bounds(SelPos& a, SelPos& b) const {
    a = sel_anchor;
    b = sel_head;
    if (b < a) std::swap(a, b);
}

const std::vector<Rect>& DocView::selection_rects(int page) {
    static const std::vector<Rect> none;
    if (!has_selection()) return none;
    SelPos a, b;
    selection_bounds(a, b);
    if (page < a.page || page > b.page) return none;
    auto it = sel_cache.find(page);
    if (it != sel_cache.end()) return it->second;
    SearchIndex* ix = host->index();
    auto pt = ix ? ix->get(page) : nullptr;
    if (!pt) return none;       // noch nicht im Index: beim nächsten Zeichnen erneut versuchen
    uint32_t s = page == a.page ? a.caret : 0;
    uint32_t e = page == b.page ? std::min<uint32_t>(b.caret, (uint32_t)pt->g.size()) : (uint32_t)pt->g.size();
    return sel_cache[page] = pt->selection_rects(s, e);
}

std::string DocView::selection_text() {
    std::string out;
    if (!has_selection() || !host->index()) return out;
    SelPos a, b;
    selection_bounds(a, b);
    std::atomic<bool> cancel{false};
    for (int p = a.page; p <= b.page; p++) {
        auto pt = host->index()->wait(p, cancel);
        if (!pt) continue;
        uint32_t s = p == a.page ? a.caret : 0;
        uint32_t e = p == b.page ? std::min<uint32_t>(b.caret, (uint32_t)pt->g.size()) : (uint32_t)pt->g.size();
        std::string t = pt->text(s, e);
        if (t.empty()) continue;
        if (!out.empty()) out += "\n";
        out += t;
    }
    return out;
}

void DocView::sel_changed() {
    sel_cache.clear();
    queue_draw();
    if (host) host->selection_changed(this);
}

void DocView::clear_selection() {
    if (sel_anchor.page < 0 && sel_head.page < 0) return;
    sel_anchor = sel_head = SelPos{};
    sel_changed();
}

void DocView::select_all() {
    if (!host || !host->doc()) return;
    host->selection_started(this);
    sel_anchor = SelPos{0, 0};
    sel_head = SelPos{host->doc()->n - 1, UINT32_MAX};
    sel_changed();
}

SelPos DocView::caret_at(double x, double y) {
    SelPos p;
    int page;
    float px, py;
    if (!locate(x, y, page, px, py, true)) return p;
    p.page = page;
    auto pt = host->index() ? host->index()->get(page) : nullptr;
    if (pt) p.caret = pt->caret_at(px, py);
    return p;
}

// ------------------------------------------------------------------ Zeiger
void DocView::update_hover(double x, double y, bool inside) {
    pointer_inside = inside;
    last_x = x;
    last_y = y;
    Document* d = host ? host->doc() : nullptr;
    if (!d || thumbs) return;
    int page = -1, idx = -1;
    float px = 0, py = 0;
    const char* cursor = nullptr;
    std::string tip;
    if (inside && locate(x, y, page, px, py, false)) {
        if (auto pd = page_data(page)) {
            for (size_t k = 0; k < pd->links.size(); k++)
                if (pd->links[k].r.contains(px, py)) { idx = (int)k; break; }
            if (idx >= 0) {
                cursor = "pointer";
                if (pd->links[idx].external) tip = pd->links[idx].uri;
            } else if (const Annot* a = pd->annot_at(px, py)) {
                if (a->type == PDF_ANNOT_TEXT || !a->text.empty()) {
                    cursor = "pointer";
                    tip = a->text.empty() ? "Leere Anmerkung" : a->text.substr(0, 600);
                }
            }
        }
        if (!cursor && !present) {
            auto pt = host->index() ? host->index()->get(page) : nullptr;
            if (pt)
                for (auto& l : pt->lines)
                    if (l.box.contains(px, py)) { cursor = "text"; break; }
        }
    }
    if (present && !cursor && cursor_hidden) cursor = "none";
    if (cursor != cursor_name) gtk_widget_set_cursor_from_name(widget, cursor_name = cursor);     // Namen sind Literale
    if (tip != tooltip) {
        tooltip = tip;
        gtk_widget_set_tooltip_text(widget, tip.empty() ? nullptr : tip.c_str());
    }
    if (idx < 0) page = -1;
    if (page == hover_page && idx == hover_link) return;
    int op = hover_page, oi = hover_link;
    hover_page = page;
    hover_link = idx;
    if (oi >= 0) host->link_leave(this, op, oi);
    if (idx >= 0) host->link_enter(this, page, idx, x, y);
    queue_draw();
}

static void on_motion(GtkEventControllerMotion*, double x, double y, gpointer data) {
    DocView* v = (DocView*)data;
    if (v->present && v->host && (std::abs(x - v->last_x) > 1 || std::abs(y - v->last_y) > 1 || !v->cursor_timer)) {
        // Präsentation: der Mauszeiger verschwindet nach kurzer Ruhe
        v->cursor_hidden = false;
        if (v->cursor_timer) g_source_remove(v->cursor_timer);
        v->cursor_timer = g_timeout_add(2500, [](gpointer d) -> gboolean {
            DocView* w = (DocView*)d;
            w->cursor_timer = 0;
            w->cursor_hidden = true;
            if (w->host) w->update_hover(w->last_x, w->last_y, w->pointer_inside);
            return G_SOURCE_REMOVE;
        }, v);
    }
    if (v->host && !v->dragging) v->update_hover(x, y, true);
    v->last_x = x;
    v->last_y = y;
}

static void on_leave(GtkEventControllerMotion*, gpointer data) {
    DocView* v = (DocView*)data;
    if (v->host) v->update_hover(v->last_x, v->last_y, false);
}


static void extend_selection(DocView* v, double x, double y) {
    SelPos p = v->caret_at(x, y);
    if (p.page < 0) return;
    if (v->press_count >= 2 && v->word_a.page >= 0) {       // wort-/zeilenweise erweitern
        int page;
        float px, py;
        if (!v->locate(x, y, page, px, py, true)) return;
        auto pt = v->host->index() ? v->host->index()->get(page) : nullptr;
        SelPos a = p, b = p;
        if (pt) {
            uint32_t s, e;
            if (v->press_count == 2) pt->word_at(px, py, s, e);
            else pt->line_at(px, py, s, e);
            a.caret = s;
            b.caret = e;
        }
        if (a < v->word_a) { v->sel_anchor = v->word_b; v->sel_head = a; }
        else { v->sel_anchor = v->word_a; v->sel_head = b; }
    } else {
        v->sel_head = p;
    }
    v->sel_changed();
}

static void thumb_drop_update(DocView* v);

static gboolean autoscroll_tick(gpointer data) {
    DocView* v = (DocView*)data;
    if (!v->dragging) {
        v->autoscroll = 0;
        return G_SOURCE_REMOVE;
    }
    double H = v->view_h(), dy = 0;
    if (v->thumbs) {
        if (v->last_y < 24) dy = std::max(-40.0, (v->last_y - 24) * 0.6 - 3);
        else if (v->last_y > H - 24) dy = std::min(40.0, (v->last_y - H + 24) * 0.6 + 3);
        if (dy != 0 && v->vadj) {
            gtk_adjustment_set_value(v->vadj, gtk_adjustment_get_value(v->vadj) + dy);
            thumb_drop_update(v);
        }
        return G_SOURCE_CONTINUE;
    }
    if (v->last_y < 0) dy = std::max(-60.0, v->last_y * 0.5 - 4);
    else if (v->last_y > H) dy = std::min(60.0, (v->last_y - H) * 0.5 + 4);
    if (dy != 0) {
        // nur innerhalb der Seite rollen (scroll_by würde am Rand alle 30 ms weiterblättern)
        if (v->vadj) gtk_adjustment_set_value(v->vadj, gtk_adjustment_get_value(v->vadj) + dy);
        extend_selection(v, v->last_x, v->last_y);
    }
    return G_SOURCE_CONTINUE;
}

static void on_drag_begin(GtkGestureDrag* g, double x, double y, gpointer data) {
    DocView* v = (DocView*)data;
    if (!v->host || !v->host->doc()) return;
    if (v->thumbs) {
        int page;
        float px, py;
        v->thumb_press = -1;
        v->drop_at = -1;
        if (!v->locate(x, y, page, px, py, false)) return;
        v->thumb_mods = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g));
        v->thumb_press = page;
        v->dragging = true;
        v->drag_moved = false;
        v->drag_x0 = x;
        v->drag_y0 = y;
        v->host->thumb_clicked(page, v->thumb_mods, false);
        return;
    }
    gtk_widget_grab_focus(v->widget);
    // Doppel-/Dreifachklick hier selbst zählen: Die Reihenfolge, in der GTK mehrere Gesten
    // desselben Tastendrucks meldet, ist nicht festgelegt.
    int dbl_ms = 400, dbl_dist = 5;
    g_object_get(gtk_widget_get_settings(v->widget), "gtk-double-click-time", &dbl_ms,
                 "gtk-double-click-distance", &dbl_dist, nullptr);
    gint64 now = g_get_monotonic_time();
    bool again = now - v->press_time < (gint64)dbl_ms * 1000 && std::abs(x - v->press_x) <= dbl_dist &&
                 std::abs(y - v->press_y) <= dbl_dist;
    v->press_count = again ? v->press_count % 3 + 1 : 1;
    v->press_time = now;
    v->press_x = x;
    v->press_y = y;
    v->dragging = true;
    v->drag_moved = false;
    v->drag_x0 = x;
    v->drag_y0 = y;
    v->host->hold(true);
    if (v->present) return;         // Präsentation: kein Markieren, ein Klick blättert
    GdkModifierType mods = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g));
    if ((mods & GDK_SHIFT_MASK) && v->sel_anchor.page >= 0) {   // Umschalt+Klick: Auswahl bis hierher
        v->press_count = 1;
        v->sel_head = v->caret_at(x, y);
        v->drag_moved = true;
        v->sel_changed();
        return;
    }
    v->host->selection_started(v);
    int page;
    float px, py;
    v->word_a = v->word_b = SelPos{};
    if (v->press_count >= 2 && v->locate(x, y, page, px, py, false)) {
        auto pt = v->host->index() ? v->host->index()->get(page) : nullptr;
        if (pt) {
            uint32_t s, e;
            if (v->press_count == 2) pt->word_at(px, py, s, e);
            else pt->line_at(px, py, s, e);
            v->word_a = SelPos{page, s};
            v->word_b = SelPos{page, e};
            v->sel_anchor = v->word_a;
            v->sel_head = v->word_b;
            v->drag_moved = true;
            v->sel_changed();
            return;
        }
    }
    v->sel_anchor = v->caret_at(x, y);
    v->sel_head = v->sel_anchor;
    v->sel_changed();
}

// Einfügestelle unter dem Zeiger: vor der ersten Seite, deren Mitte darunter liegt
static void thumb_drop_update(DocView* v) {
    int n = (int)v->tops.size();
    double y = v->last_y + (v->vadj ? gtk_adjustment_get_value(v->vadj) : 0);
    int at = n;
    for (int i = v->page_at(std::max(0.0, y - 400)); i < n; i++)
        if (v->tops[i] + v->lh[i] / 2 > y) { at = i; break; }
    if (at != v->drop_at) {
        v->drop_at = at;
        v->queue_draw();
    }
}

static void on_drag_update(GtkGestureDrag* g, double dx, double dy, gpointer data) {
    DocView* v = (DocView*)data;
    if (v->thumbs) {        // ausgewählte Seiten an eine andere Stelle ziehen
        if (!v->dragging || !v->edit_mode || v->thumb_press < 0) return;
        if (!v->drag_moved && dx * dx + dy * dy < 64) return;
        v->drag_moved = true;
        v->last_x = v->drag_x0 + dx;
        v->last_y = v->drag_y0 + dy;
        thumb_drop_update(v);
        if (!v->autoscroll && (v->last_y < 24 || v->last_y > v->view_h() - 24))
            v->autoscroll = g_timeout_add(30, autoscroll_tick, v);
        return;
    }
    if (!v->dragging || v->present) return;
    if (!v->drag_moved && dx * dx + dy * dy < 9) return;
    v->drag_moved = true;
    v->last_x = v->drag_x0 + dx;
    v->last_y = v->drag_y0 + dy;
    extend_selection(v, v->last_x, v->last_y);
    if (!v->autoscroll && (v->last_y < 0 || v->last_y > v->view_h()))
        v->autoscroll = g_timeout_add(30, autoscroll_tick, v);
}

// Abgebrochenes Ziehen (ein anderes Element übernimmt die Eingabe): es kommt kein drag-end
static void on_drag_cancel(GtkGesture*, GdkEventSequence*, gpointer data) {
    DocView* v = (DocView*)data;
    if (!v->dragging) return;
    v->dragging = false;
    if (v->thumbs) {
        v->drop_at = -1;
        v->thumb_press = -1;
        v->queue_draw();
        return;
    }
    if (v->host) v->host->hold(false);
}

static void on_drag_end(GtkGestureDrag* g, double dx, double dy, gpointer data) {
    DocView* v = (DocView*)data;
    if (!v->dragging) return;
    v->dragging = false;
    if (v->thumbs) {
        int at = v->drop_at, page = v->thumb_press;
        v->drop_at = -1;
        v->thumb_press = -1;
        v->queue_draw();
        if (!v->host || page < 0) return;
        if (v->drag_moved && at >= 0) v->host->thumbs_dropped(at);
        else if (!v->drag_moved) v->host->thumb_clicked(page, v->thumb_mods, true);
        return;
    }
    if (v->host) v->host->hold(false);
    if (v->host && v->pointer_inside) v->update_hover(v->last_x, v->last_y, true);
    if (!v->host || v->drag_moved) return;
    // Klick ohne Ziehen: Anmerkung öffnen oder Link folgen
    int page;
    float px, py;
    double x = v->drag_x0 + dx, y = v->drag_y0 + dy;
    bool on_page = v->locate(x, y, page, px, py, false);
    auto pd = on_page ? v->page_data(page) : nullptr;
    if (v->present) {
        if (const Link* l = pd ? pd->link_at(px, py) : nullptr) {
            Link copy = *l;
            v->host->activate_link(v, copy);
        } else {
            v->host->present_click(v, 1);
        }
        return;
    }
    if (!pd) return;
    if (const Link* l = pd->link_at(px, py)) {
        Link copy = *l;
        v->host->activate_link(v, copy);
    } else if (const Annot* a = pd->annot_at(px, py)) {
        if (a->type == PDF_ANNOT_TEXT || !a->text.empty()) {
            Annot copy = *a;
            v->host->annot_clicked(v, page, copy);
        }
    }
}

static void on_right_click(GtkGestureClick*, int, double x, double y, gpointer data) {
    DocView* v = (DocView*)data;
    if (!v->host || !v->host->doc() || v->thumbs) return;
    if (v->present) v->host->present_click(v, -1);
    else v->host->context_menu(v, x, y);
}

static gboolean on_scroll(GtkEventControllerScroll* c, double dx, double dy, gpointer data) {
    DocView* v = (DocView*)data;
    GdkModifierType mods = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(c));
    if (!(mods & GDK_CONTROL_MASK) && v->host && !v->continuous && v->vadj && dy != 0) {
        // Einzelseiten: am oberen/unteren Rand blättert das Mausrad zur nächsten Seite
        double val = gtk_adjustment_get_value(v->vadj);
        double hi = gtk_adjustment_get_upper(v->vadj) - gtk_adjustment_get_page_size(v->vadj);
        bool edge = dy > 0 ? val >= hi - 0.5 : val <= 0.5;
        if (!edge) {
            v->wheel_acc = 0;
            return FALSE;
        }
        bool smooth = gtk_event_controller_scroll_get_unit(c) == GDK_SCROLL_UNIT_SURFACE;
        gint64 now = g_get_monotonic_time();
        if (smooth) {       // Touchpad: erst nach einem deutlichen Wisch, und nicht mehrfach je Geste
            if ((v->wheel_acc > 0) != (dy > 0)) v->wheel_acc = 0;
            if (now - v->last_flip < 450000) {     // der Rest desselben Wischs zählt nicht weiter
                v->wheel_acc = 0;
                return TRUE;
            }
            v->wheel_acc += dy;
            if (std::abs(v->wheel_acc) < 90) return TRUE;
        } else if (now - v->last_flip < 120000) {
            return TRUE;
        }
        v->wheel_acc = 0;
        v->last_flip = now;
        v->flip(dy > 0 ? 1 : -1);
        return TRUE;
    }
    if (!(mods & GDK_CONTROL_MASK) || !v->host) return FALSE;      // normales Scrollen
    double step = dy;
    if (gtk_event_controller_scroll_get_unit(c) == GDK_SCROLL_UNIT_SURFACE) step = dy / 40.0;   // Touchpad
    v->host->zoom_by(v, std::pow(1.1, -step), v->last_x, v->last_y);
    return TRUE;
}

static void on_pinch_begin(GtkGesture*, GdkEventSequence*, gpointer data) {
    DocView* v = (DocView*)data;
    v->pinch_start = v->scale;
}

static void on_pinch(GtkGestureZoom* g, double factor, gpointer data) {
    DocView* v = (DocView*)data;
    double cx, cy;
    if (!v->host || !gtk_gesture_get_bounding_box_center(GTK_GESTURE(g), &cx, &cy)) return;
    v->host->zoom_by(v, v->pinch_start * factor / v->scale, cx, cy);
}

static gboolean on_key(GtkEventControllerKey*, guint key, guint, GdkModifierType mods, gpointer data) {
    DocView* v = (DocView*)data;
    if (!v->host || !v->host->doc() || !v->vadj) return FALSE;
    if (mods & (GDK_CONTROL_MASK | GDK_ALT_MASK)) return FALSE;
    key = gdk_keyval_to_lower(key);     // auch mit Feststelltaste
    double H = v->view_h();
    bool shift = mods & GDK_SHIFT_MASK;
    switch (key) {
        case GDK_KEY_Down: case GDK_KEY_j: v->scroll_by(0, 60); return TRUE;
        case GDK_KEY_Up: case GDK_KEY_k: v->scroll_by(0, -60); return TRUE;
        case GDK_KEY_Left: case GDK_KEY_h:
            if (!v->continuous && v->content_w <= v->view_w() + 1) v->flip(-1);
            else v->scroll_by(-60, 0);
            return TRUE;
        case GDK_KEY_Right: case GDK_KEY_l:
            if (!v->continuous && v->content_w <= v->view_w() + 1) v->flip(1);
            else v->scroll_by(60, 0);
            return TRUE;
        case GDK_KEY_Page_Down: v->scroll_by(0, H * 0.9); return TRUE;
        case GDK_KEY_Page_Up: v->scroll_by(0, -H * 0.9); return TRUE;
        case GDK_KEY_space: v->scroll_by(0, shift ? -H * 0.9 : H * 0.9); return TRUE;
        case GDK_KEY_BackSpace: v->scroll_by(0, -H * 0.9); return TRUE;
        case GDK_KEY_Home:
            if (!v->continuous) v->scroll_to(0, 0, NAN, v->pad);
            else gtk_adjustment_set_value(v->vadj, 0);
            return TRUE;
        case GDK_KEY_End:
            if (!v->continuous) v->scroll_to((int)v->tops.size() - 1, 0, NAN, v->pad);
            else gtk_adjustment_set_value(v->vadj, gtk_adjustment_get_upper(v->vadj));
            return TRUE;
    }
    return FALSE;
}

void DocView::detach() {
    if (host && host->renderer()) host->renderer()->drop_view(this);
    host = nullptr;
    if (autoscroll) {
        g_source_remove(autoscroll);
        autoscroll = 0;
    }
    if (cursor_timer) {
        g_source_remove(cursor_timer);
        cursor_timer = 0;
    }
}

DocView* boarsview::doc_view_new(ViewHost* host, void* owner, double pad) {
    JDocView* w = (JDocView*)g_object_new(J_TYPE_DOC_VIEW, nullptr);
    DocView* v = w->v;
    v->host = host;
    v->owner = owner;
    v->pad = pad;
    if (!v->hadj) set_adj(v, &v->hadj, nullptr);
    if (!v->vadj) set_adj(v, &v->vadj, nullptr);

    GtkEventController* motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), v);
    g_signal_connect(motion, "enter", G_CALLBACK(on_motion), v);
    g_signal_connect(motion, "leave", G_CALLBACK(on_leave), v);
    gtk_widget_add_controller(v->widget, motion);

    // Nicht sichtbar (Seitenleiste eingeklappt, andere Registerkarte): keine Kacheln mehr anfordern
    g_signal_connect(v->widget, "unmap", G_CALLBACK(+[](GtkWidget*, gpointer data) {
        DocView* v = (DocView*)data;
        if (v->host && v->host->renderer()) v->host->renderer()->drop_view(v);
    }), v);

    GtkGesture* drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), 1);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin), v);
    g_signal_connect(drag, "drag-update", G_CALLBACK(on_drag_update), v);
    g_signal_connect(drag, "drag-end", G_CALLBACK(on_drag_end), v);
    g_signal_connect(drag, "cancel", G_CALLBACK(on_drag_cancel), v);
    gtk_widget_add_controller(v->widget, GTK_EVENT_CONTROLLER(drag));

    GtkGesture* rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), 3);
    g_signal_connect(rclick, "pressed", G_CALLBACK(on_right_click), v);
    gtk_widget_add_controller(v->widget, GTK_EVENT_CONTROLLER(rclick));

    GtkEventController* wheel = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    gtk_event_controller_set_propagation_phase(wheel, GTK_PHASE_CAPTURE);
    g_signal_connect(wheel, "scroll", G_CALLBACK(on_scroll), v);
    gtk_widget_add_controller(v->widget, wheel);

    GtkGesture* pinch = gtk_gesture_zoom_new();
    g_signal_connect(pinch, "begin", G_CALLBACK(on_pinch_begin), v);
    g_signal_connect(pinch, "scale-changed", G_CALLBACK(on_pinch), v);
    gtk_widget_add_controller(v->widget, GTK_EVENT_CONTROLLER(pinch));

    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key), v);
    gtk_widget_add_controller(v->widget, keys);
    return v;
}
