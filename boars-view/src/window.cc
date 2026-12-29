// Hauptfenster: Kopfleiste, Suche, Seitenleiste, Link-Vorschauen, Anmerkungen.
#include "window.h"
#include <set>

#include "docview.h"
#include "mathpreview.h"
#include "mathquery.h"

#include <adwaita.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <thread>

namespace boarsview {

// ------------------------------------------------------------------ Einstellungen
static const double PX_PER_PT = 96.0 / 72.0;        // 100 % = 96 dpi
static const double PREVIEW_WIDTH_FRAC = 0.85;      // maximale Vorschau-Breite relativ zum Fenster
static const double PREVIEW_HEIGHT_FRAC = 0.42;
static const double POPUP_PAD = 6;
static const int OPEN_DELAY_MS = 280;               // Verzögerung, bis eine Vorschau erscheint
static const int CLOSE_DELAY_MS = 450;              // Verzögerung, bis unbenutzte Vorschauen schließen
static const double PAGE_GAP = 10;
static const double TARGET_TOP_PX = 3;
static const size_t MAX_RESULT_ROWS = 3000;
static const size_t MAX_HITS = 200000;      // danach bricht die Suche ab (ein Buchstabe in einem dicken Buch)

struct Color { const char* name; float rgb[3]; };
static const Color HIGHLIGHT_COLORS[] = {
    {"Gelb", {1.0f, 0.88f, 0.30f}}, {"Grün", {0.49f, 0.88f, 0.49f}},
    {"Rosa", {1.0f, 0.62f, 0.78f}}, {"Blau", {0.49f, 0.78f, 1.0f}}};

// ------------------------------------------------------------------ kleine Helfer
static std::string S(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char* s = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    std::string out = s;
    g_free(s);
    return out;
}

using Fn = std::function<void()>;

static void fn_call(gpointer d) { (*(Fn*)d)(); }
static void fn_free(gpointer d, GClosure*) { delete (Fn*)d; }

// Signal -> Funktion ohne Argumente (die Argumente des Signals werden ignoriert)
static gulong on(gpointer obj, const char* signal, Fn f) {
    return g_signal_connect_data(obj, signal, G_CALLBACK(fn_call), new Fn(std::move(f)), fn_free, G_CONNECT_SWAPPED);
}

static guint later(guint ms, Fn f) {
    return g_timeout_add_full(G_PRIORITY_DEFAULT, ms, [](gpointer d) -> gboolean {
        (*(Fn*)d)();
        return G_SOURCE_REMOVE;
    }, new Fn(std::move(f)), [](gpointer d) { delete (Fn*)d; });
}

static void cancel(guint& id) {
    if (id) g_source_remove(id);
    id = 0;
}

static std::string esc(const std::string& s) {
    char* e = g_markup_escape_text(s.c_str(), -1);
    std::string out = e;
    g_free(e);
    return out;
}

static std::string basename_of(const std::string& path) {
    char* b = g_path_get_basename(path.c_str());
    std::string out = b;
    g_free(b);
    return out;
}

static void set_margins(GtkWidget* w, int m) {
    gtk_widget_set_margin_top(w, m);
    gtk_widget_set_margin_bottom(w, m);
    gtk_widget_set_margin_start(w, m);
    gtk_widget_set_margin_end(w, m);
}

// ------------------------------------------------------------------ gespeicherte Einstellungen
struct Settings {
    GKeyFile* kf = g_key_file_new();
    std::string file;
    Settings() {
        std::string dir = std::string(g_get_user_config_dir()) + "/boars-view";
        g_mkdir_with_parents(dir.c_str(), 0700);
        file = dir + "/settings.ini";
        g_key_file_load_from_file(kf, file.c_str(), G_KEY_FILE_NONE, nullptr);
    }
    double num(const char* key, double def) {
        GError* e = nullptr;
        double v = g_key_file_get_double(kf, "ui", key, &e);
        if (e) { g_error_free(e); return def; }
        return v;
    }
    std::string str(const char* key, const char* def) {
        char* v = g_key_file_get_string(kf, "ui", key, nullptr);
        std::string out = v ? v : def;
        g_free(v);
        return out;
    }
    void set(const char* key, double v) { g_key_file_set_double(kf, "ui", key, v); }
    void set(const char* key, const std::string& v) { g_key_file_set_string(kf, "ui", key, v.c_str()); }
    static std::string pos_key(const std::string& path) {      // Pfade können [ ] = enthalten, Schlüssel nicht
        char* h = g_compute_checksum_for_string(G_CHECKSUM_SHA1, path.c_str(), -1);
        std::string k = h;
        g_free(h);
        return k;
    }
    bool position(const std::string& path, int& page, double& y) {
        char* v = g_key_file_get_string(kf, "positions", pos_key(path).c_str(), nullptr);
        if (!v) return false;
        bool ok = sscanf(v, "%d:%lf", &page, &y) == 2;
        g_free(v);
        return ok;
    }
    void set_position(const std::string& path, int page, double y) {
        gsize n = 0;
        char** keys = g_key_file_get_keys(kf, "positions", &n, nullptr);
        for (gsize i = 0; keys && i + 300 < n; i++) g_key_file_remove_key(kf, "positions", keys[i], nullptr);   // die ältesten
        g_strfreev(keys);
        std::string k = pos_key(path);
        g_key_file_remove_key(kf, "positions", k.c_str(), nullptr);     // ans Ende: zuletzt benutzt
        g_key_file_set_string(kf, "positions", k.c_str(), S("%d:%.1f", page, y).c_str());
    }
    void save() { g_key_file_save_to_file(kf, file.c_str(), nullptr); }
};

static Settings& settings() {
    static Settings s;
    return s;
}

// ------------------------------------------------------------------ Suche im Hintergrund
struct Win;

struct SearchJob {
    std::atomic<bool> cancel{false};
    Query q;
    std::shared_ptr<SearchIndex> index;
    int n = 0;
    Win* win = nullptr;
};

struct SearchBatch {
    std::shared_ptr<SearchJob> job;
    std::vector<Hit> hits;
    std::vector<std::string> rows;
    int pages_done = 0;
    bool done = false;
    bool capped = false;
};

struct Preview {
    GtkWidget* frame = nullptr;
    DocView* view = nullptr;
    DocView* origin_view = nullptr;     // Ansicht und Link, die die Vorschau ausgelöst haben
    int origin_page = -1, origin_idx = -1;
    bool origin_hover = true;           // Zeiger steht (noch) auf dem auslösenden Link
    bool pointer_in = false;            // Zeiger steht in der Vorschau
};

// ------------------------------------------------------------------ Fenster
struct Win : ViewHost {
    GtkApplication* app = nullptr;
    GtkWidget* window = nullptr;
    AdwToolbarView* toolbar = nullptr;
    AdwWindowTitle* title = nullptr;
    AdwOverlaySplitView* split = nullptr;
    AdwToastOverlay* toasts = nullptr;
    GtkWidget* overlay = nullptr;
    GtkWidget* scroller = nullptr;
    GtkWidget* status_page = nullptr;
    GtkWidget* content_stack = nullptr;
    DocView* view = nullptr;
    DocView* thumbs = nullptr;          // Seiten-Miniaturen in der Seitenleiste
    GtkWidget* searchbar = nullptr;
    GtkWidget* search_entry = nullptr;
    GtkWidget* search_label = nullptr;
    GtkWidget* case_btn = nullptr;
    GtkWidget* formula_revealer = nullptr;
    GtkWidget* formula_area = nullptr;
    GtkWidget* formula_label = nullptr;
    GtkWidget* page_entry = nullptr;
    GtkWidget* page_total = nullptr;
    GtkWidget* zoom_button = nullptr;
    GtkWidget* side_stack = nullptr;
    GtkWidget* outline_view = nullptr;
    GtkWidget* outline_empty = nullptr;
    GtkWidget* results_view = nullptr;
    GtkStringList* results_model = nullptr;
    GtkSingleSelection* results_sel = nullptr;
    bool results_internal = false;

    std::shared_ptr<Document> document;
    std::shared_ptr<Renderer> rend;
    std::shared_ptr<SearchIndex> idx;
    std::vector<OutlineItem> outline;
    std::vector<std::vector<int>> outline_kids;
    GFileMonitor* monitor = nullptr;
    guint reload_timer = 0;
    guint poll_timer = 0;
    struct FileSig {
        bool ok = false;
        gint64 mtime_ns = 0;
        gint64 size = 0;
        guint64 inode = 0;
        bool operator==(const FileSig& o) const { return ok == o.ok && mtime_ns == o.mtime_ns && size == o.size && inode == o.inode; }
    } file_sig;                         // Stand der Datei beim letzten Laden/Speichern
    FileSig read_sig();
    static FileSig sig_of(const std::string& path);
    bool schedule_reload();
    gint64 ignore_monitor_until = 0;
    int reload_tries = 0;

    bool previews_enabled = true;
    bool invert_pages = true;
    bool fullscreen = false;
    bool closing = false;
    int shown_page = -1;

    // Suche
    std::shared_ptr<SearchJob> job;
    Query query;
    std::vector<Hit> hits;
    std::unordered_map<int, std::vector<SearchRect>> hits_by_page;
    int cur_hit = -1;
    int keep_hit = -1;                  // Treffernummer, die nach dem Neuladen wieder gewählt wird
    bool hits_capped = false;
    int search_start_page = 0;
    int search_pages_done = 0;
    bool searching = false;
    guint search_ui_timer = 0;

    // Vorschauen
    std::vector<Preview*> stack;
    guint open_timer = 0, prune_timer = 0;
    DocView* open_view = nullptr;
    int open_page = -1, open_idx = -1;
    int holds = 0;

    // Verlauf
    struct Pos { int page; double y; };
    std::vector<Pos> back_stack, fwd_stack;

    DocView* active_view = nullptr;     // Ansicht mit der letzten Auswahl
    GSimpleAction* act_save = nullptr;
    GSimpleAction* act_copy = nullptr;
    std::vector<std::string> test_cmds;

    // --- ViewHost
    Document* doc() override { return document.get(); }
    Renderer* renderer() override { return rend.get(); }
    SearchIndex* index() override { return idx.get(); }
    bool dark_ui() override { return adw_style_manager_get_dark(adw_style_manager_get_default()); }
    bool dark_pages() override { return invert_pages && dark_ui(); }
    const std::vector<SearchRect>* search_rects(int page) override {
        // nach dem Neuladen bleiben die alten Markierungen stehen, bis die Suche die Seite neu hat
        auto& m = !stale_marks.empty() && page >= search_pages_done ? stale_marks : hits_by_page;
        auto it = m.find(page);
        return it == m.end() ? nullptr : &it->second;
    }
    std::unordered_map<int, std::vector<SearchRect>> stale_marks;

    int current_hit() override { return cur_hit < 0 && !stale_marks.empty() ? stale_cur : cur_hit; }
    int stale_cur = -1;
    void link_enter(DocView* v, int page, int idx_, double x, double y) override;
    void link_leave(DocView* v, int page, int idx_) override;
    void activate_link(DocView* v, const Link& link) override;
    void annot_clicked(DocView* v, int page, const Annot& annot) override { edit_note(v, page, annot); }
    void context_menu(DocView* v, double x, double y) override;
    void selection_started(DocView* v) override;
    void selection_changed(DocView* v) override;
    void view_scrolled(DocView* v) override;
    void zoom_by(DocView* v, double factor, double x, double y) override;
    void hold(bool on_) override;
    void thumb_clicked(int page, GdkModifierType mods, bool release) override;
    void thumbs_dropped(int before) override;
    bool page_selected(int page) override { return page_sel.count(page) != 0; }

    // --- Seiten bearbeiten (Werkzeugleiste, ein-/ausblendbar): Auswahl in der Miniaturleiste
    bool edit_mode = false;
    std::set<int> page_sel;
    int sel_anchor = -1;
    GtkWidget* edit_bar = nullptr;
    GtkWidget* edit_label = nullptr;
    GtkWidget* undo_btn = nullptr;
    std::vector<std::shared_ptr<Document>> undo_docs;      // frühere Stände (Rückgängig)
    bool editing = false;                                   // eine Änderung läuft gerade
    void set_edit_mode(bool on_);
    void edit_ui();
    std::vector<int> edit_targets();                        // Auswahl, sonst die aktuelle Seite
    void apply_pages(PageOp op, std::function<std::set<int>(int added)> new_sel, const char* what);
    void rotate_pages(int degrees);
    void delete_pages();
    void move_pages(int dir);
    void insert_pages();
    void export_pages();
    void undo_pages();
    void show_document(std::shared_ptr<Document> d, std::set<int> sel);
    void insert_files(const std::vector<std::string>& paths);
    void export_to(const std::string& path);
    GtkWidget* build_edit_bar();
    void sync_thumbs();

    // --- Aufbau
    void build();
    void build_actions();
    GtkWidget* build_search_bar();
    GtkWidget* build_sidebar();
    void add_action(const char* name, std::vector<const char*> accels, Fn f, GSimpleAction** out = nullptr);
    void toast(const std::string& text);
    void error(const std::string& msg, const std::string& detail);
    void update_title();
    void update_page_ui();
    void update_zoom_ui();
    void update_bars();
    void redraw_all();
    // Einmal-Timer, der nach dem Schließen des Fensters nichts mehr tut
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    void soon(guint ms, Fn f) { later(ms, [a = alive, f = std::move(f)] { if (*a) f(); }); }
    gulong dark_handler = 0, scheme_handler = 0;
    int shown_pct = -1, shown_fit = -1;
    bool search_quiet = false;          // Suche nach dem Neuladen wiederholt: Ansicht und Seitenleiste nicht anfassen
    bool told_changed = false;
    bool typing();
    std::vector<DocView*> all_views();

    // --- Dokument
    void open_dialog();
    void load(const std::string& path, const std::string& password = "");
    void ask_password(const std::string& path);
    struct Opened {
        std::shared_ptr<Document> doc;
        std::vector<OutlineItem> outline;
        std::string err;
        bool need_pw = false;
        FileSig sig;                    // Stand der Datei, bevor sie gelesen wurde
        bool edited = false;            // kein neuer Stand der Datei, sondern bearbeitete Seiten
    };
    static Opened open_document(const std::string& path, const std::string& password);
    void install(Opened& o, bool keep_position, std::shared_ptr<Renderer> ready = nullptr);
    // Neuladen ohne Flackern: der neue Stand wird im Hintergrund gerendert und erst gezeigt, wenn
    // die sichtbaren Kacheln fertig sind.
    struct Staged { Opened o; std::shared_ptr<Renderer> r; std::vector<TileKey> keys; int gen = 0; };
    std::shared_ptr<Staged> staged;
    void stage_reload(Opened& o, int gen);
    void finish_reload(std::shared_ptr<Staged> st);
    void drop_staged();
    void watch_file();
    void try_reload(bool by_user = false);
    int load_gen = 0;                   // jedes Öffnen/Neuladen zählt hoch; ältere Ergebnisse verfallen
    std::string opening;                // Name der Datei, die gerade im Hintergrund geöffnet wird
    bool saving = false;
    bool close_asked = false;           // Schließen wartet auf die Antwort oder das Speichern
    int doc_busy = 0;                   // laufende Speichervorgänge im Hintergrund (auch Kopie, Druckvorlage)
    std::vector<Fn> after_save;         // läuft, sobald das laufende Speichern gelungen ist
    bool busy_saving();
    // Führt work in einem eigenen Thread aus; done bekommt das Ergebnis im Hauptthread (nicht mehr,
    // wenn das Fenster inzwischen zu ist). Die Anwendung bleibt so lange am Leben.
    template <class W, class D> void background(W work, D done) {
        g_application_hold(G_APPLICATION(app));
        std::thread([a = alive, app = app, work = std::move(work), done = std::move(done)]() mutable {
            auto r = std::make_shared<decltype(work())>(work());
            later(0, [a, app, r, done = std::move(done)]() mutable {
                if (*a) done(*r);
                g_application_release(G_APPLICATION(app));
            });
        }).detach();
    }
    std::vector<std::string> print_temps;
    void remember_position();
    void save(Fn then = nullptr);
    void save_copy();
    void print();
    void print_file(const std::string& path, bool temp);
    void confirm_unsaved(Fn then);
    void fill_outline();
    void cleanup();

    // --- Navigation
    void push_history();
    void go(int page, double y_pt, double x_pt = NAN, bool push = true);
    void go_back();
    void go_forward();
    void set_zoom(double scale, double ax = -1, double ay = -1);
    void set_fit(int mode);
    void toggle_fullscreen();
    bool on_escape();
    bool on_key(guint key, GdkModifierType mods);
    bool highlight_links = true;
    int lay_columns = 1, lay_first = 0;     // Darstellung der Hauptansicht
    bool lay_continuous = true;
    void apply_layout();

    // Präsentation
    struct Presentation {
        bool on = false;
        GtkWidget* slide_win = nullptr;     // die Folie, bildschirmfüllend
        DocView* slide = nullptr;
        GtkWidget* console = nullptr;       // Referentenansicht (zweiter Bildschirm)
        DocView* cur = nullptr;
        DocView* next = nullptr;
        GtkWidget* timer_label = nullptr;
        GtkWidget* clock_label = nullptr;
        GtkWidget* page_label = nullptr;
        GtkWidget* next_label = nullptr;
        GtkWidget* pause_btn = nullptr;
        int page = 0;
        bool blank = false;
        bool swapped = false;
        bool windowed = false;              // nur ein Bildschirm: beide als normale Fenster
        GtkWidget* console_content = nullptr;
        gint64 started = 0, banked = 0;     // laufende Zeit seit started + angesammelte Zeit
        bool running = true;
        guint tick = 0;
        guint inhibit = 0;
    } pres;
    void start_presentation(bool force_console = false);
    std::vector<GdkMonitor*> distinct_monitors();
    void present_swap();
    void stop_presentation();
    void present_go(int page);
    void present_update();
    void present_place();
    bool present_key(guint key, GdkModifierType mods);
    DocView* present_view();
    void present_click(DocView* v, int dir) override { if (pres.on) present_go(pres.page + dir); }
    bool show_links() override { return highlight_links; }

    // --- Suche
    void open_search();
    void start_search(bool quiet = false, int keep = -1);
    void cancel_search();
    void apply_batch(SearchBatch* b);
    void search_step(int delta);
    void show_match();
    void search_ui();

    // --- Vorschauen
    int depth(DocView* v);
    void do_open(DocView* v, int page, int idx_, double x, double y);
    void schedule_prune();
    void prune();
    void close_from(size_t index);
    void reset_previews();

    // --- Auswahl, Anmerkungen, Bilder
    void copy_selection(DocView* v = nullptr);
    void content_changed();
    void highlight_selection(DocView* v, int type, const float rgb[3]);
    void edit_note(DocView* v, int page, const Annot& annot);
    void save_image(int page, float x, float y, bool to_clipboard);

#ifdef BOARSVIEW_TESTING
    void run_test();
#endif
};

// ------------------------------------------------------------------ Meldungen
void Win::toast(const std::string& text) {
    AdwToast* t = adw_toast_new(text.c_str());
    adw_toast_set_timeout(t, 3);
    adw_toast_overlay_add_toast(toasts, t);
}

void Win::error(const std::string& msg, const std::string& detail) {
    AdwDialog* d = adw_alert_dialog_new(msg.c_str(), detail.empty() ? nullptr : detail.c_str());
    adw_alert_dialog_add_response(ADW_ALERT_DIALOG(d), "ok", "OK");
    adw_dialog_present(d, window);
}

std::vector<DocView*> Win::all_views() {
    std::vector<DocView*> out = {view};
    if (thumbs) out.push_back(thumbs);
    if (pres.on)
        for (DocView* v : {pres.slide, pres.cur, pres.next})
            if (v) out.push_back(v);
    for (auto* p : stack) out.push_back(p->view);
    return out;
}

void Win::redraw_all() {
    for (auto* v : all_views()) v->queue_draw();
}

void Win::update_title() {
    if (!document) {
        adw_window_title_set_title(title, "Boar's View");
        adw_window_title_set_subtitle(title, opening.empty() ? "" : ("Öffne „" + opening + "“ …").c_str());
        gtk_window_set_title(GTK_WINDOW(window), "Boar's View");
    } else {
        std::string name = (document->dirty ? "• " : "") + basename_of(document->path);
        adw_window_title_set_title(title, name.c_str());
        adw_window_title_set_subtitle(title, opening.empty() ? document->title.c_str() : ("Öffne „" + opening + "“ …").c_str());
        gtk_window_set_title(GTK_WINDOW(window), name.c_str());
    }
    g_simple_action_set_enabled(act_save, document && document->dirty);
}

void Win::update_page_ui() {
    if (!document) {
        gtk_editable_set_text(GTK_EDITABLE(page_entry), "");
        gtk_label_set_text(GTK_LABEL(page_total), "");
        return;
    }
    int p = view->current_page();
    if (p == shown_page) return;
    shown_page = p;
    sync_thumbs();
    if (!gtk_widget_has_focus(gtk_widget_get_first_child(page_entry)))
        gtk_editable_set_text(GTK_EDITABLE(page_entry), S("%d", p + 1).c_str());
    gtk_label_set_text(GTK_LABEL(page_total), S("von %d", document->n).c_str());
}

// Aktuelle Seite in der Miniatur-Leiste hervorheben und in Sicht holen.
void Win::sync_thumbs() {
    if (!thumbs || !document) return;
    int p = view->current_page();
    thumbs->mark_page = p;
    thumbs->queue_draw();
    if (p < 0 || p >= (int)thumbs->tops.size() || !gtk_widget_get_mapped(thumbs->widget)) return;
    double vy = gtk_adjustment_get_value(thumbs->vadj), H = thumbs->view_h();
    if (thumbs->tops[p] < vy || thumbs->tops[p] + thumbs->lh[p] > vy + H)
        thumbs->scroll_to(p, 0, NAN, std::max(12.0, (H - thumbs->lh[p]) / 3));
}

void Win::update_zoom_ui() {
    int pct = (int)std::lround(view->scale / PX_PER_PT * 100);
    if (pct == shown_pct && view->fit == shown_fit) return;     // wird bei jedem Scrollschritt gerufen
    shown_pct = pct;
    shown_fit = view->fit;
    const char* suffix = view->fit == FIT_WIDTH ? " ↔" : view->fit == FIT_PAGE ? " ↕" : "";
    gtk_menu_button_set_label(GTK_MENU_BUTTON(zoom_button), S("%d %%%s", (int)std::lround(view->scale / PX_PER_PT * 100), suffix).c_str());
}

void Win::update_bars() {
    bool search_on = gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(searchbar));
    adw_toolbar_view_set_reveal_top_bars(toolbar, !fullscreen || search_on);
}

// ------------------------------------------------------------------ ViewHost
void Win::view_scrolled(DocView* v) {
    if (pres.on && (v == pres.slide || v == pres.cur)) {    // in der Präsentation geblättert (Mausrad)
        int p = v->current_page();
        if (p != pres.page) present_go(p);
        return;
    }
    if (v != view) return;
    update_page_ui();
    update_zoom_ui();
}

void Win::zoom_by(DocView* v, double factor, double x, double y) {
    if (v == view) {
        set_zoom(view->scale * factor, x, y);
        return;
    }
    int d = depth(v);       // Vorschau: nur diese zoomen, ihre Unter-Vorschauen schließen
    if (d < 0) return;
    close_from(d);
    v->set_scale(v->scale * factor, x, y);
}

void Win::hold(bool on_) {
    if (on_) {
        holds++;
    } else {
        holds = std::max(0, holds - 1);
        if (!holds) schedule_prune();
    }
}

void Win::selection_started(DocView* v) {
    for (auto* o : all_views())
        if (o != v) o->clear_selection();       // die Auswahl aller anderen Ansichten verfällt
    active_view = v;
    schedule_prune();
}

void Win::selection_changed(DocView* v) {
    if (v->has_selection()) active_view = v;
    else schedule_prune();
    bool any = false;
    for (auto* o : all_views()) any = any || o->has_selection();
    g_simple_action_set_enabled(act_copy, any);
    if (v->has_selection() && !v->dragging) {       // wie üblich: Auswahl auch in die Primärauswahl
        SelPos a, b;
        v->selection_bounds(a, b);
        if (b.page - a.page <= 40) {    // „Alles auswählen“ in einem Buch: nicht den ganzen Text zusammensetzen
            std::string t = v->selection_text();
            if (!t.empty() && t.size() < 200000) gdk_clipboard_set_text(gtk_widget_get_primary_clipboard(window), t.c_str());
        }
    }
}

void Win::copy_selection(DocView* v) {
    if (!v) {
        std::vector<DocView*> with;
        for (auto* o : all_views())
            if (o->has_selection()) with.push_back(o);
        if (with.empty()) return;
        v = std::find(with.begin(), with.end(), active_view) != with.end() ? active_view : with[0];
    }
    if (idx && !idx->finished()) {      // nicht die Oberfläche anhalten, bis der Index so weit ist
        SelPos a, b;
        v->selection_bounds(a, b);
        for (int p = a.page; p <= b.page; p++)
            if (!idx->ready(p)) {
                toast("Der Text wird noch eingelesen – bitte gleich noch einmal kopieren");
                return;
            }
    }
    std::string t = v->selection_text();
    if (!t.empty()) gdk_clipboard_set_text(gtk_widget_get_clipboard(window), t.c_str());
}

// ------------------------------------------------------------------ Vorschauen (verkettet)
// Eine Vorschau bleibt offen, solange der Zeiger in ihr steht, oder noch auf dem Link steht, der
// sie ausgelöst hat, oder eine darüberliegende (Unter-)Vorschau offen bleibt.
int Win::depth(DocView* v) {
    if (v == view) return 0;
    for (size_t i = 0; i < stack.size(); i++)
        if (stack[i]->view == v) return (int)i + 1;
    return -1;
}

void Win::link_enter(DocView* v, int page, int idx_, double x, double y) {
    if (!previews_enabled || !document) return;
    auto pd = v->page_data(page);
    if (!pd || idx_ >= (int)pd->links.size()) return;
    const Link& l = pd->links[idx_];
    if (l.external || l.page < 0) return;
    int d = depth(v);
    if (d < 0) return;
    if (d < (int)stack.size() && stack[d]->origin_view == v && stack[d]->origin_page == page && stack[d]->origin_idx == idx_) {
        stack[d]->origin_hover = true;      // die Vorschau zu diesem Link ist schon offen
        cancel(open_timer);
        return;
    }
    cancel(open_timer);
    open_view = v;
    open_page = page;
    open_idx = idx_;
    open_timer = later(OPEN_DELAY_MS, [=, this] {
        open_timer = 0;
        do_open(v, page, idx_, x, y);
    });
}

void Win::link_leave(DocView* v, int page, int idx_) {
    if (open_timer && open_view == v && open_page == page && open_idx == idx_) cancel(open_timer);
    int d = depth(v);
    if (d >= 0 && d < (int)stack.size() && stack[d]->origin_view == v && stack[d]->origin_page == page && stack[d]->origin_idx == idx_)
        stack[d]->origin_hover = false;
    schedule_prune();
}

static void preview_enter(GtkEventControllerMotion*, double, double, gpointer data) { ((Preview*)data)->pointer_in = true; }

void Win::do_open(DocView* v, int page, int idx_, double x, double y) {
    int d = depth(v);
    if (d < 0 || !document) return;
    auto pd = v->page_data(page);
    if (!pd || idx_ >= (int)pd->links.size()) return;
    Link l = pd->links[idx_];
    if (l.page < 0 || l.page >= document->n) return;
    close_from(d);      // alte Vorschauen dieser Ebene und darüber schließen

    Preview* p = new Preview;
    p->origin_view = v;
    p->origin_page = page;
    p->origin_idx = idx_;
    double s = v->scale;                    // gleiche Schriftgröße wie die Ansicht, aus der sie kommt
    double ow = gtk_widget_get_width(overlay), oh = gtk_widget_get_height(overlay);
    Size tsz = document->size(l.page);
    double max_w = std::clamp(ow * PREVIEW_WIDTH_FRAC, 300.0, 1100.0);
    double max_h = std::clamp(oh * PREVIEW_HEIGHT_FRAC, 180.0, 760.0);

    p->view = doc_view_new(this, p, POPUP_PAD);
    p->view->scale = s;
    p->view->layout();
    int cw = (int)std::min(max_w, std::ceil(tsz.w * s) + 2 * POPUP_PAD + 2);
    int ch = (int)std::min(max_h, p->view->total_h);
    if (std::isfinite(l.y)) {
        p->view->has_marker = true;
        p->view->marker_page = l.page;
        p->view->marker_x = l.x;
        p->view->marker_y = l.y;
    }
    p->view->scroll_to(l.page, std::isfinite(l.y) ? l.y : 0, l.x, std::isfinite(l.y) ? TARGET_TOP_PX : POPUP_PAD);

    GtkWidget* sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), p->view->widget);
    gtk_widget_set_size_request(sw, cw, ch);
    gtk_widget_set_overflow(sw, GTK_OVERFLOW_HIDDEN);
    gtk_widget_add_css_class(sw, "bv-preview-scroll");

    GtkWidget* cap = gtk_label_new(S("Seite %d", l.page + 1).c_str());
    gtk_label_set_xalign(GTK_LABEL(cap), 0);
    gtk_widget_add_css_class(cap, "dim-label");
    gtk_widget_add_css_class(cap, "caption-heading");

    p->frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(p->frame, "bv-preview");
    gtk_box_append(GTK_BOX(p->frame), cap);
    gtk_box_append(GTK_BOX(p->frame), sw);
    gtk_widget_set_halign(p->frame, GTK_ALIGN_START);
    gtk_widget_set_valign(p->frame, GTK_ALIGN_START);

    // Lage: unter dem Link (wenn dort Platz ist, sonst darüber), nahe am Zeiger
    Size osz = document->size(page);
    double ky = v->lh[page] / osz.h;
    double vy = v->vadj ? gtk_adjustment_get_value(v->vadj) : 0;
    graphene_point_t top_in = GRAPHENE_POINT_INIT((float)x, (float)(v->tops[page] - vy + l.r.y0 * ky)), top_out;
    graphene_point_t bot_in = GRAPHENE_POINT_INIT((float)x, (float)(v->tops[page] - vy + l.r.y1 * ky)), bot_out;
    if (!gtk_widget_compute_point(v->widget, overlay, &top_in, &top_out)) top_out = top_in;
    if (!gtk_widget_compute_point(v->widget, overlay, &bot_in, &bot_out)) bot_out = bot_in;
    int fw = cw + 14, fh = ch + 42;         // samt Rahmen und Titel
    double px = std::clamp(top_out.x - fw * 0.3, 8.0, std::max(8.0, ow - fw - 8));
    double below = bot_out.y + 5, above = top_out.y - 5 - fh;
    double py = below + fh <= oh - 6 ? below : (above >= 6 ? above : (oh - bot_out.y > top_out.y ? below : std::max(6.0, above)));
    gtk_widget_set_margin_start(p->frame, (int)px);
    gtk_widget_set_margin_top(p->frame, (int)std::max(0.0, py));

    GtkEventController* motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(preview_enter), p);
    on(motion, "leave", [this, p] {
        p->pointer_in = false;
        schedule_prune();
    });
    gtk_widget_add_controller(p->frame, motion);

    stack.push_back(p);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), p->frame);
}

void Win::schedule_prune() {
    if (!*alive) return;
    cancel(prune_timer);
    prune_timer = later(CLOSE_DELAY_MS, [this] {
        prune_timer = 0;
        prune();
    });
}

void Win::prune() {
    if (holds) return;      // Menü, Notiz oder Ziehen aktiv: hold(false) plant das Aufräumen erneut
    bool keep = false;
    int first_dead = -1;
    for (int i = (int)stack.size() - 1; i >= 0; i--) {
        Preview* p = stack[i];
        // Eine Vorschau mit Textauswahl bleibt offen, damit man danach kopieren/markieren kann
        bool alive = keep || p->pointer_in || p->origin_hover || p->view->has_selection();
        if (!alive) first_dead = i;
        keep = alive;
    }
    if (first_dead >= 0) close_from(first_dead);
}

void Win::close_from(size_t index) {
    while (stack.size() > index) {      // oberste zuerst
        Preview* p = stack.back();
        stack.pop_back();
        if (active_view == p->view) active_view = nullptr;
        if (open_view == p->view) cancel(open_timer);
        p->view->detach();
        gtk_overlay_remove_overlay(GTK_OVERLAY(overlay), p->frame);
        delete p;
    }
    bool any = false;
    for (auto* o : all_views()) any = any || o->has_selection();
    if (act_copy) g_simple_action_set_enabled(act_copy, any);
}

void Win::reset_previews() {
    cancel(open_timer);
    cancel(prune_timer);
    holds = 0;
    close_from(0);
}

// ------------------------------------------------------------------ Navigation
void Win::push_history() {
    if (!document) return;
    Pos p;
    view->position(p.page, p.y);
    back_stack.push_back(p);
    if (back_stack.size() > 200) back_stack.erase(back_stack.begin());
    fwd_stack.clear();
}

void Win::go(int page, double y_pt, double x_pt, bool push) {
    if (!document) return;
    if (push) push_history();
    view->scroll_to(std::clamp(page, 0, document->n - 1), y_pt, x_pt, y_pt > 0 ? TARGET_TOP_PX : PAGE_GAP);
}

void Win::go_back() {
    if (back_stack.empty() || !document) return;
    Pos cur;
    view->position(cur.page, cur.y);
    fwd_stack.push_back(cur);
    Pos p = back_stack.back();
    back_stack.pop_back();
    view->scroll_to(p.page, p.y);
}

void Win::go_forward() {
    if (fwd_stack.empty() || !document) return;
    Pos cur;
    view->position(cur.page, cur.y);
    back_stack.push_back(cur);
    Pos p = fwd_stack.back();
    fwd_stack.pop_back();
    view->scroll_to(p.page, p.y);
}

void Win::activate_link(DocView* v, const Link& link) {
    // verzögert, weil dabei Vorschauen (und damit die klickende Ansicht) abgebaut werden
    Link l = link;
    bool in_pres = pres.on && v && v->present;
    soon(0, [this, l, in_pres] {
        if (in_pres && !l.external && l.page >= 0) {
            if (pres.on) present_go(l.page);
            return;
        }
        reset_previews();
        if (l.external) {
            GtkUriLauncher* launcher = gtk_uri_launcher_new(l.uri.c_str());
            gtk_uri_launcher_launch(launcher, GTK_WINDOW(window), nullptr, nullptr, nullptr);
            g_object_unref(launcher);
        } else if (l.page >= 0) {
            go(l.page, std::isfinite(l.y) ? l.y : 0, l.x);
        }
    });
}

void Win::set_zoom(double scale, double ax, double ay) {
    if (!document) return;
    reset_previews();
    view->fit = FIT_NONE;
    if (ax < 0) { ax = view->view_w() / 2; ay = 0; }
    view->set_scale(scale, ax, ay);
    update_zoom_ui();
}

void Win::set_fit(int mode) {
    reset_previews();
    view->set_fit(mode);
    gtk_widget_queue_allocate(view->widget);
    update_zoom_ui();
}

void Win::toggle_fullscreen() {
    fullscreen = !fullscreen;
    if (fullscreen) gtk_window_fullscreen(GTK_WINDOW(window));
    else gtk_window_unfullscreen(GTK_WINDOW(window));
    update_bars();
}

// Tasten ohne Strg/Alt sind bewusst keine fensterweiten Kürzel: die würden auch beim Tippen in
// Suchfeld, Seitenfeld oder Notiz greifen. Sie kommen hier nur an, wenn kein Eingabefeld sie
// verbraucht hat.
bool Win::typing() {
    GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(window));
    return focus && (GTK_IS_TEXT(focus) || GTK_IS_TEXT_VIEW(focus) || GTK_IS_EDITABLE(focus));
}

bool Win::on_key(guint key, GdkModifierType mods) {
    if (key == GDK_KEY_Escape) return on_escape();
    if (typing() || !document) return false;
    key = gdk_keyval_to_lower(key);     // auch mit Feststelltaste
    bool ctrl = mods & GDK_CONTROL_MASK;
    if (mods & (GDK_ALT_MASK | GDK_SUPER_MASK)) return false;
    if (ctrl) {
        if (key == GDK_KEY_Home || key == GDK_KEY_KP_Home) { go(0, 0); return true; }
        if (key == GDK_KEY_End || key == GDK_KEY_KP_End) { go(document->n - 1, 0); return true; }
        return false;
    }
    switch (key) {
        case GDK_KEY_plus: case GDK_KEY_KP_Add: case GDK_KEY_equal: set_zoom(view->scale * 1.2); return true;
        case GDK_KEY_minus: case GDK_KEY_KP_Subtract: set_zoom(view->scale / 1.2); return true;
        case GDK_KEY_w: set_fit(FIT_WIDTH); return true;
        case GDK_KEY_f: set_fit(FIT_PAGE); return true;
        case GDK_KEY_n:
        case GDK_KEY_p: {
            int dir = key == GDK_KEY_n ? 1 : -1;
            if ((mods & GDK_SHIFT_MASK) && lay_columns == 2) {
                // Doppelseiten um eine Seite versetzen: aus 2–3 wird 3–4 (die Paarung wechselt
                // zwischen gerade/ungerade links)
                int target = view->row_first(view->current_page()) + dir;
                if (target < 0 || target >= document->n) return true;
                g_action_group_activate_action(G_ACTION_GROUP(window), "page-layout",
                                               g_variant_new_string(lay_first == 0 ? "dual-cover" : "dual"));
                go(target, 0, NAN, false);
            } else {
                go(view->step_page(dir), 0, NAN, false);
            }
            return true;
        }
        case GDK_KEY_slash: open_search(); return true;
        case GDK_KEY_c: g_action_group_activate_action(G_ACTION_GROUP(window), "continuous", nullptr); return true;
        case GDK_KEY_d:
            g_action_group_activate_action(G_ACTION_GROUP(window), "page-layout",
                                           g_variant_new_string(lay_columns == 1 ? "dual" : lay_first == 0 ? "dual-cover" : "single"));
            return true;
    }
    return false;
}

bool Win::on_escape() {
    if (!stack.empty()) { close_from(stack.size() - 1); return true; }
    if (gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(searchbar))) {
        gtk_search_bar_set_search_mode(GTK_SEARCH_BAR(searchbar), FALSE);
        gtk_widget_grab_focus(view->widget);
        return true;
    }
    if (fullscreen) { toggle_fullscreen(); return true; }
    if (view->has_selection()) { view->clear_selection(); return true; }
    return false;
}

// ------------------------------------------------------------------ Darstellung
void Win::apply_layout() {
    if (!view) return;
    reset_previews();
    view->set_layout(lay_columns, lay_first, lay_continuous);
    update_page_ui();
    update_zoom_ui();
}

// ------------------------------------------------------------------ Präsentation
// Die Folie füllt einen Bildschirm (schwarzer Grund, ganze Seite). Gibt es einen zweiten
// Bildschirm, zeigt der die Referentenansicht: aktuelle und nächste Folie, Stoppuhr, Uhrzeit.
DocView* Win::present_view() {
    DocView* v = doc_view_new(this, nullptr, 0);
    v->present = true;
    v->continuous = false;
    v->fit = FIT_PAGE;
    gtk_widget_set_hexpand(v->widget, TRUE);
    gtk_widget_set_vexpand(v->widget, TRUE);
    v->document_changed();
    return v;
}

static std::string clock_text(gint64 seconds) {
    if (seconds >= 3600) return S("%d:%02d:%02d", (int)(seconds / 3600), (int)(seconds / 60 % 60), (int)(seconds % 60));
    return S("%02d:%02d", (int)(seconds / 60), (int)(seconds % 60));
}

// Die Bildschirme, die Verschiedenes zeigen: von gespiegelten (gleicher oder überlappender Bereich
// der Arbeitsfläche) zählt nur einer.
// Referentenansicht: links knapp zwei Drittel für die aktuelle Folie, rechts aber genug Platz,
// damit die Knöpfe in eine Zeile passen
static int console_split(int width) {
    return std::max(width / 2, std::min(width * 64 / 100, width - 520));
}

std::vector<GdkMonitor*> Win::distinct_monitors() {
    std::vector<GdkMonitor*> out;
    std::vector<GdkRectangle> areas;
    GListModel* mons = gdk_display_get_monitors(gtk_widget_get_display(window));
    for (guint i = 0; i < g_list_model_get_n_items(mons); i++) {
        GdkMonitor* m = GDK_MONITOR(g_list_model_get_item(mons, i));
        g_object_unref(m);      // die Liste hält ihn
        GdkRectangle r;
        gdk_monitor_get_geometry(m, &r);
        bool mirrored = false;
        for (auto& a : areas) mirrored = mirrored || gdk_rectangle_intersect(&a, &r, nullptr);
        if (mirrored) continue;
        areas.push_back(r);
        out.push_back(m);
    }
    return out;
}

void Win::start_presentation(bool force_console) {
    if (!document || pres.on) return;
    reset_previews();
    // Referentenansicht nur mit einem zweiten, eigenständigen Bildschirm. Gespiegelte Bildschirme
    // zeigen dasselbe Bild und zählen als einer – dort (und mit nur einem Bildschirm) gibt es nur
    // die Folie. (force_console: zwei gewöhnliche Fenster, nur für die Selbsttests.)
    guint monitors = (guint)distinct_monitors().size();
    pres = Presentation{};
    pres.on = true;
    pres.page = view->current_page();
    pres.windowed = force_console && monitors < 2;
    bool console = force_console || monitors >= 2;

    auto add_keys = [this](GtkWidget* w) {
        GtkEventController* k = gtk_event_controller_key_new();
        gtk_event_controller_set_propagation_phase(k, GTK_PHASE_CAPTURE);
        g_signal_connect(k, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType m, gpointer d) -> gboolean {
            return ((Win*)d)->present_key(key, m);
        }), this);
        gtk_widget_add_controller(w, k);
        g_signal_connect(w, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer d) -> gboolean {
            Win* self = (Win*)d;
            self->soon(0, [self] { self->stop_presentation(); });
            return TRUE;
        }), this);
    };

    pres.slide_win = gtk_window_new();
    gtk_window_set_application(GTK_WINDOW(pres.slide_win), app);
    gtk_window_set_title(GTK_WINDOW(pres.slide_win), ("Präsentation – " + basename_of(document->path)).c_str());
    gtk_window_set_default_size(GTK_WINDOW(pres.slide_win), 960, 600);
    gtk_widget_add_css_class(pres.slide_win, "bv-present");
    pres.slide = present_view();
    gtk_window_set_child(GTK_WINDOW(pres.slide_win), pres.slide->widget);
    add_keys(pres.slide_win);

    if (console) {
        pres.console = gtk_window_new();
        gtk_window_set_application(GTK_WINDOW(pres.console), app);
        gtk_window_set_title(GTK_WINDOW(pres.console), ("Referentenansicht – " + basename_of(document->path)).c_str());
        gtk_window_set_default_size(GTK_WINDOW(pres.console), 1180, 680);
        gtk_widget_add_css_class(pres.console, "bv-console");
        pres.cur = present_view();
        pres.next = present_view();
        auto caption = [](const char* text) {
            GtkWidget* l = gtk_label_new(text);
            gtk_label_set_xalign(GTK_LABEL(l), 0);
            gtk_widget_add_css_class(l, "bv-caption");
            return l;
        };
        GtkWidget* left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        gtk_box_append(GTK_BOX(left), caption("Aktuelle Folie"));
        gtk_box_append(GTK_BOX(left), pres.cur->widget);
        gtk_widget_set_hexpand(left, TRUE);

        pres.next_label = caption("Nächste Folie");
        pres.timer_label = gtk_label_new("00:00");
        gtk_widget_add_css_class(pres.timer_label, "bv-timer");
        gtk_label_set_xalign(GTK_LABEL(pres.timer_label), 0);
        pres.clock_label = gtk_label_new("");
        gtk_widget_add_css_class(pres.clock_label, "bv-clock");
        gtk_label_set_xalign(GTK_LABEL(pres.clock_label), 1);
        gtk_widget_set_hexpand(pres.clock_label, TRUE);
        gtk_widget_set_valign(pres.clock_label, GTK_ALIGN_END);
        GtkWidget* times = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        gtk_box_append(GTK_BOX(times), pres.timer_label);
        gtk_box_append(GTK_BOX(times), pres.clock_label);
        pres.page_label = gtk_label_new("");
        gtk_widget_add_css_class(pres.page_label, "bv-slideno");
        gtk_label_set_xalign(GTK_LABEL(pres.page_label), 0);

        auto button = [](const char* label, const char* tip) {
            GtkWidget* b = gtk_button_new_with_label(label);
            gtk_widget_set_tooltip_text(b, tip);
            gtk_widget_set_focus_on_click(b, FALSE);
            gtk_widget_set_focusable(b, FALSE);     // Leertaste soll blättern, nicht den Knopf drücken
            return b;
        };
        GtkWidget* prev_b = button("◀", "Zurück (←)");
        GtkWidget* next_b = button("▶", "Weiter (→, Leertaste)");
        pres.pause_btn = button("Pause", "Stoppuhr anhalten/fortsetzen (T)");
        GtkWidget* reset_b = button("Auf 0:00", "Stoppuhr zurücksetzen (R)");
        GtkWidget* swap_b = button("Tauschen", "Folie und Referentenansicht tauschen die Bildschirme (S)");
        GtkWidget* end_b = button("Beenden", "Präsentation beenden (Esc)");
        on(prev_b, "clicked", [this] { present_go(pres.page - 1); });
        on(next_b, "clicked", [this] { present_go(pres.page + 1); });
        on(pres.pause_btn, "clicked", [this] { present_key(GDK_KEY_t, (GdkModifierType)0); });
        on(reset_b, "clicked", [this] { present_key(GDK_KEY_r, (GdkModifierType)0); });
        on(swap_b, "clicked", [this] { present_key(GDK_KEY_s, (GdkModifierType)0); });
        on(end_b, "clicked", [this] { later(0, [this] { stop_presentation(); }); });
        // alle Knöpfe in einer Zeile; reicht die Breite nicht, bricht die Zeile um
        GtkWidget* buttons = adw_wrap_box_new();
        adw_wrap_box_set_child_spacing(ADW_WRAP_BOX(buttons), 6);
        adw_wrap_box_set_line_spacing(ADW_WRAP_BOX(buttons), 6);
        for (GtkWidget* b : {prev_b, next_b, pres.pause_btn, reset_b, swap_b, end_b}) adw_wrap_box_append(ADW_WRAP_BOX(buttons), b);

        GtkWidget* right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_box_append(GTK_BOX(right), pres.next_label);
        gtk_box_append(GTK_BOX(right), pres.next->widget);
        gtk_box_append(GTK_BOX(right), times);
        gtk_box_append(GTK_BOX(right), pres.page_label);
        gtk_box_append(GTK_BOX(right), buttons);

        GtkWidget* paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
        gtk_paned_set_start_child(GTK_PANED(paned), left);
        gtk_paned_set_end_child(GTK_PANED(paned), right);
        gtk_paned_set_resize_start_child(GTK_PANED(paned), TRUE);
        gtk_paned_set_resize_end_child(GTK_PANED(paned), TRUE);
        gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);
        gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);  // (sonst misst GtkPaned die rechte Seite 1 px zu schmal)
        gtk_widget_set_margin_top(left, 12);
        gtk_widget_set_margin_bottom(left, 12);
        gtk_widget_set_margin_start(left, 12);
        gtk_widget_set_margin_end(left, 8);
        gtk_widget_set_margin_top(right, 12);
        gtk_widget_set_margin_bottom(right, 12);
        for (GtkWidget* c = gtk_widget_get_first_child(right); c; c = gtk_widget_get_next_sibling(c)) {
            gtk_widget_set_margin_start(c, 8);      // (Ränder am Kasten selbst verrechnet GtkPaned um 1 px falsch)
            gtk_widget_set_margin_end(c, 12);
        }
        gtk_window_set_child(GTK_WINDOW(pres.console), paned);
        pres.console_content = paned;
        add_keys(pres.console);
        g_object_set_data(G_OBJECT(pres.console), "paned", paned);
    }

    pres.started = g_get_monotonic_time();
    if (pres.console)       // Uhr und Stoppuhr; ohne Referentenansicht gibt es nichts zu aktualisieren
        pres.tick = g_timeout_add(500, [](gpointer d) -> gboolean {
            ((Win*)d)->present_update();
            return G_SOURCE_CONTINUE;
        }, this);
    pres.inhibit = gtk_application_inhibit(app, GTK_WINDOW(pres.slide_win), GTK_APPLICATION_INHIBIT_IDLE, "Präsentation");
    int start = pres.page;
    pres.page = -1;
    present_go(start);
    present_place();
    if (pres.console) {
        gtk_window_present(GTK_WINDOW(pres.console));
        GtkWidget* paned = GTK_WIDGET(g_object_get_data(G_OBJECT(pres.console), "paned"));
        soon(80, [this, paned] {       // links zwei Drittel für die aktuelle Folie
            if (pres.on && pres.console) gtk_paned_set_position(GTK_PANED(paned), console_split(gtk_widget_get_width(paned)));
        });
    }
    gtk_window_present(GTK_WINDOW(pres.slide_win));
}

// Verteilt die Fenster auf die Bildschirme: die Folie auf den anderen Bildschirm als das
// Hauptfenster (meist der Beamer), die Referentenansicht auf den eigenen.
void Win::present_place() {
    if (!pres.on) return;
    if (pres.windowed) return;      // ein Bildschirm, zwei gewöhnliche Fenster
    GdkDisplay* dpy = gtk_widget_get_display(window);
    std::vector<GdkMonitor*> mons = distinct_monitors();
    GdkSurface* surf = gtk_native_get_surface(GTK_NATIVE(window));
    GdkMonitor* at = surf ? gdk_display_get_monitor_at_surface(dpy, surf) : nullptr;
    GdkMonitor* mine = nullptr;
    GdkMonitor* other = nullptr;
    GdkRectangle here = {};
    if (at) gdk_monitor_get_geometry(at, &here);
    for (GdkMonitor* m : mons) {        // "mine": der Bildschirm (oder sein Spiegelbild), auf dem das Hauptfenster liegt
        GdkRectangle r;
        gdk_monitor_get_geometry(m, &r);
        if (!mine && (!at || m == at || gdk_rectangle_intersect(&r, &here, nullptr))) mine = m;
    }
    if (!mine && !mons.empty()) mine = mons[0];
    for (GdkMonitor* m : mons)
        if (m != mine && !other) other = m;
    if (!pres.console || !other) {
        gtk_window_fullscreen(GTK_WINDOW(pres.slide_win));
        if (pres.console) gtk_window_fullscreen(GTK_WINDOW(pres.console));
        return;
    }
    gtk_window_fullscreen_on_monitor(GTK_WINDOW(pres.slide_win), other);
    gtk_window_fullscreen_on_monitor(GTK_WINDOW(pres.console), mine);
}

// Folie und Referentenansicht tauschen die Bildschirme. Getauscht wird der Inhalt der beiden
// Fenster, nicht ihr Platz: ein bildschirmfüllendes Fenster auf einen anderen Bildschirm zu
// schicken, machen nicht alle Fensterverwalter mit.
void Win::present_swap() {
    if (!pres.on || !pres.console) return;
    pres.swapped = !pres.swapped;
    GtkWidget* slide = pres.slide->widget;
    GtkWidget* cons = pres.console_content;
    g_object_ref(slide);
    g_object_ref(cons);
    gtk_window_set_focus(GTK_WINDOW(pres.slide_win), nullptr);      // kein Fokus, der am alten Fenster hängen bleibt
    gtk_window_set_focus(GTK_WINDOW(pres.console), nullptr);
    gtk_window_set_child(GTK_WINDOW(pres.slide_win), nullptr);
    gtk_window_set_child(GTK_WINDOW(pres.console), nullptr);
    GtkWidget* slide_host = pres.swapped ? pres.console : pres.slide_win;
    GtkWidget* cons_host = pres.swapped ? pres.slide_win : pres.console;
    gtk_window_set_child(GTK_WINDOW(slide_host), slide);
    gtk_window_set_child(GTK_WINDOW(cons_host), cons);
    g_object_unref(slide);
    g_object_unref(cons);
    gtk_widget_add_css_class(slide_host, "bv-present");
    gtk_widget_remove_css_class(slide_host, "bv-console");
    gtk_widget_add_css_class(cons_host, "bv-console");
    gtk_widget_remove_css_class(cons_host, "bv-present");
    std::string name = document ? basename_of(document->path) : "";
    gtk_window_set_title(GTK_WINDOW(slide_host), ("Präsentation – " + name).c_str());
    gtk_window_set_title(GTK_WINDOW(cons_host), ("Referentenansicht – " + name).c_str());
    pres.slide->queue_draw();
    soon(80, [this, cons] {     // die Teilung wieder passend zur Breite des neuen Bildschirms
        if (pres.on && pres.console_content == cons) gtk_paned_set_position(GTK_PANED(cons), console_split(gtk_widget_get_width(cons)));
    });
}

void Win::present_go(int page) {
    if (!pres.on || !document) return;
    page = std::clamp(page, 0, document->n - 1);
    if (page == pres.page) return;
    pres.page = page;
    pres.slide->scroll_to(page, 0);
    if (pres.cur) pres.cur->scroll_to(page, 0);
    if (pres.next) {
        bool has_next = page + 1 < document->n;
        if (has_next) pres.next->scroll_to(page + 1, 0);
        gtk_widget_set_opacity(pres.next->widget, has_next ? 1 : 0);
        gtk_label_set_text(GTK_LABEL(pres.next_label), has_next ? "Nächste Folie" : "Ende der Präsentation");
    }
    present_update();
}

void Win::present_update() {
    if (!pres.on || !pres.console) return;
    gint64 us = pres.banked + (pres.running ? g_get_monotonic_time() - pres.started : 0);
    gtk_label_set_text(GTK_LABEL(pres.timer_label), clock_text(us / G_USEC_PER_SEC).c_str());
    GDateTime* now = g_date_time_new_now_local();
    char* t = g_date_time_format(now, "%H:%M");
    gtk_label_set_text(GTK_LABEL(pres.clock_label), t);
    g_free(t);
    g_date_time_unref(now);
    gtk_label_set_text(GTK_LABEL(pres.page_label), S("Folie %d von %d", pres.page + 1, document ? document->n : 0).c_str());
    gtk_button_set_label(GTK_BUTTON(pres.pause_btn), pres.running ? "Pause" : "Weiter");
    if (pres.running) gtk_widget_remove_css_class(pres.timer_label, "dim-label");
    else gtk_widget_add_css_class(pres.timer_label, "dim-label");
}

bool Win::present_key(guint key, GdkModifierType mods) {
    if (!pres.on) return false;
    if (mods & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) return false;
    key = gdk_keyval_to_lower(key);
    switch (key) {
        case GDK_KEY_Right: case GDK_KEY_Down: case GDK_KEY_space: case GDK_KEY_Page_Down: case GDK_KEY_n:
        case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_j: case GDK_KEY_l:
            if (key == GDK_KEY_space && (mods & GDK_SHIFT_MASK)) present_go(pres.page - 1);
            else present_go(pres.page + 1);
            return true;
        case GDK_KEY_Left: case GDK_KEY_Up: case GDK_KEY_BackSpace: case GDK_KEY_Page_Up: case GDK_KEY_p:
        case GDK_KEY_k: case GDK_KEY_h:
            present_go(pres.page - 1);
            return true;
        case GDK_KEY_Home: present_go(0); return true;
        case GDK_KEY_End: present_go(document ? document->n - 1 : 0); return true;
        case GDK_KEY_b: case GDK_KEY_period:
            pres.blank = !pres.blank;
            gtk_widget_set_opacity(pres.slide->widget, pres.blank ? 0 : 1);
            return true;
        case GDK_KEY_t:
            if (pres.running) pres.banked += g_get_monotonic_time() - pres.started;
            else pres.started = g_get_monotonic_time();
            pres.running = !pres.running;
            present_update();
            return true;
        case GDK_KEY_r:
            pres.banked = 0;
            pres.started = g_get_monotonic_time();
            present_update();
            return true;
        case GDK_KEY_s:
            present_swap();
            return true;
        case GDK_KEY_f: case GDK_KEY_F11:
            for (GtkWidget* w : {pres.slide_win, pres.console}) {
                if (!w) continue;
                if (gtk_window_is_fullscreen(GTK_WINDOW(w))) gtk_window_unfullscreen(GTK_WINDOW(w));
                else gtk_window_fullscreen(GTK_WINDOW(w));
            }
            return true;
        case GDK_KEY_Escape: case GDK_KEY_q: case GDK_KEY_F5:
            soon(0, [this] { stop_presentation(); });
            return true;
    }
    return false;
}

void Win::stop_presentation() {
    if (!pres.on) return;
    Presentation p = pres;
    pres = Presentation{};
    if (p.tick) g_source_remove(p.tick);
    if (p.inhibit) gtk_application_uninhibit(app, p.inhibit);
    for (DocView* v : {p.slide, p.cur, p.next})
        if (v) v->detach();
    if (p.console) gtk_window_destroy(GTK_WINDOW(p.console));
    if (p.slide_win) gtk_window_destroy(GTK_WINDOW(p.slide_win));
    if (view && document && p.page >= 0) {     // im Hauptfenster dort weitermachen, wo die Präsentation stand
        if (p.page != view->current_page()) go(p.page, 0, NAN, false);
        gtk_window_present(GTK_WINDOW(window));
    }
}

// ------------------------------------------------------------------ Suche
void Win::open_search() {
    gtk_search_bar_set_search_mode(GTK_SEARCH_BAR(searchbar), TRUE);
    update_bars();
    gtk_widget_grab_focus(search_entry);
    gtk_editable_select_region(GTK_EDITABLE(search_entry), 0, -1);
    // Markierten Text gleich als Suchtext übernehmen
    if (active_view && active_view->has_selection()) {
        std::string t = active_view->selection_text();
        if (!t.empty() && t.size() < 80 && t.find('\n') == std::string::npos) {
            gtk_editable_set_text(GTK_EDITABLE(search_entry), t.c_str());
            gtk_editable_select_region(GTK_EDITABLE(search_entry), 0, -1);
        }
    }
}

void Win::cancel_search() {
    if (job) job->cancel = true;
    job.reset();
    hits.clear();
    hits_by_page.clear();
    stale_marks.clear();
    cur_hit = -1;
    keep_hit = -1;
    hits_capped = false;
    searching = false;
    search_pages_done = 0;
    results_internal = true;
    guint n = g_list_model_get_n_items(G_LIST_MODEL(results_model));
    if (n) gtk_string_list_splice(results_model, 0, n, nullptr);
    results_internal = false;
}

void Win::start_search(bool quiet, int keep) {
    search_quiet = quiet;
    if (quiet && keep < 0) keep = cur_hit;  // nach dem Neuladen beim selben Treffer bleiben
    auto old_marks = quiet ? std::move(hits_by_page) : decltype(hits_by_page)();
    int old_cur = cur_hit;
    cancel_search();
    keep_hit = keep;
    std::string text = gtk_editable_get_text(GTK_EDITABLE(search_entry));
    bool active = gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(searchbar));
    bool math = false;
    if (!text.empty() && active) {
        query = parse_query(text, QueryMode::Auto, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(case_btn)));
        const Query& mq = query.formula ? *query.formula : query;     // was die Formelvorschau zeigt
        math = mq.math;
        if (math) {
            std::string label = "auch als Formel" + (mq.describe.empty() ? std::string() : ": " + mq.describe);
            gtk_label_set_text(GTK_LABEL(formula_label), label.c_str());
        }
        if (document && idx && !query.empty_all()) {
            job = std::make_shared<SearchJob>();
            job->q = query;
            job->index = idx;
            job->n = document->n;
            job->win = this;
            searching = true;
            stale_marks = std::move(old_marks);
            stale_cur = old_cur;        // die Hervorhebung des aktuellen Treffers bleibt
            search_start_page = view->current_page();
            std::thread([j = job] {
                auto batch = std::make_unique<SearchBatch>();
                auto last = std::chrono::steady_clock::now();
                size_t rows = 0, total = 0;
                auto flush = [&](bool done, int pages) {
                    batch->job = j;
                    batch->done = done;
                    batch->pages_done = pages;
                    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer d) -> gboolean {
                        SearchBatch* b = (SearchBatch*)d;
                        if (!b->job->cancel) b->job->win->apply_batch(b);
                        delete b;
                        return G_SOURCE_REMOVE;
                    }, batch.release(), nullptr);
                    batch = std::make_unique<SearchBatch>();
                    last = std::chrono::steady_clock::now();
                };
                for (int p = 0; p < j->n && !j->cancel; p++) {
                    // Wird der Index noch aufgebaut, folgt die Suche dem Aufbau Seite für Seite.
                    auto pt = j->index->wait(p, j->cancel);
                    if (j->cancel) return;
                    if (pt) {
                        size_t before = batch->hits.size();
                        search_page(*pt, j->q, p, batch->hits);
                        total += batch->hits.size() - before;
                        for (size_t k = before; k < batch->hits.size() && rows < MAX_RESULT_ROWS; k++, rows++) {
                            std::string a, b, c;
                            pt->snippet(batch->hits[k].g0, batch->hits[k].g1, 28, a, b, c);
                            batch->rows.push_back(S("<span alpha=\"55%%\">S. %d</span>  %s<b>%s</b>%s", p + 1,
                                                    esc(a).c_str(), esc(b).c_str(), esc(c).c_str()));
                        }
                    }
                    auto now = std::chrono::steady_clock::now();
                    if (total >= MAX_HITS) {
                        batch->capped = true;
                        break;
                    }
                    if (now - last > std::chrono::milliseconds(30)) flush(false, p + 1);
                }
                if (!j->cancel) flush(true, j->n);
            }).detach();
        }
    }
    gtk_revealer_set_reveal_child(GTK_REVEALER(formula_revealer), math && !text.empty() && active);
    gtk_widget_queue_draw(formula_area);
    if (searching && !quiet && adw_overlay_split_view_get_show_sidebar(split))
        gtk_stack_set_visible_child_name(GTK_STACK(side_stack), "search");
    search_ui();
    redraw_all();
}

void Win::apply_batch(SearchBatch* b) {
    if (b->job != job) return;
    size_t base = hits.size();
    for (size_t i = 0; i < b->hits.size(); i++) {
        Hit& h = b->hits[i];
        auto& list = hits_by_page[h.page];
        for (auto& r : h.rects) list.push_back(SearchRect{(int)(base + i), r});
        hits.push_back(std::move(h));
    }
    if (!b->rows.empty()) {
        std::vector<const char*> strs;
        for (auto& r : b->rows) strs.push_back(r.c_str());
        strs.push_back(nullptr);
        results_internal = true;
        gtk_string_list_splice(results_model, g_list_model_get_n_items(G_LIST_MODEL(results_model)), 0, strs.data());
        results_internal = false;
    }
    search_pages_done = b->pages_done;
    hits_capped = hits_capped || b->capped;
    if (b->done) {
        searching = false;
        stale_marks.clear();
    }
    if (keep_hit >= 0) {
        if ((int)hits.size() > keep_hit) cur_hit = keep_hit;
        else if (b->done && !hits.empty()) cur_hit = (int)hits.size() - 1;
        if (cur_hit >= 0 || b->done) keep_hit = -1;
    } else if (cur_hit < 0 && !hits.empty()) {
        // Erster Treffer ab der aktuellen Seite; gibt es dort keinen, der allererste.
        for (size_t i = base; i < hits.size(); i++)
            if (hits[i].page >= search_start_page) { cur_hit = (int)i; break; }
        if (cur_hit < 0 && b->done) cur_hit = 0;
        if (cur_hit >= 0 && !search_quiet) show_match();
    }
    search_ui();
    redraw_all();
}

void Win::search_step(int delta) {
    int n = (int)hits.size();
    if (!n) return;
    cur_hit = cur_hit < 0 ? (delta > 0 ? 0 : n - 1) : ((cur_hit + delta) % n + n) % n;
    show_match();
    search_ui();
    redraw_all();
}

void Win::show_match() {
    if (cur_hit < 0 || cur_hit >= (int)hits.size()) return;
    const Hit& h = hits[cur_hit];
    // Nur scrollen, wenn der Treffer nicht schon gut sichtbar ist
    Size sz = document->size(h.page);
    double vy = gtk_adjustment_get_value(view->vadj), H = view->view_h();
    double y0 = view->tops[h.page] + h.uni.y0 * view->lh[h.page] / sz.h;
    double y1 = view->tops[h.page] + h.uni.y1 * view->lh[h.page] / sz.h;
    if (y0 < vy + 20 || y1 > vy + H - 40) view->scroll_to(h.page, h.uni.y0, NAN, H / 3);
    double W = view->view_w();
    if (view->content_w > W) {
        double x0 = view->page_x(h.page) + h.uni.x0 * view->lw[h.page] / sz.w;
        double x1 = view->page_x(h.page) + h.uni.x1 * view->lw[h.page] / sz.w;
        if (x0 < 10 || x1 > W - 10) view->scroll_by(x0 - W / 3, 0);
    }
    if ((guint)cur_hit < g_list_model_get_n_items(G_LIST_MODEL(results_model))) {
        results_internal = true;
        gtk_single_selection_set_selected(results_sel, cur_hit);
        if (gtk_widget_get_mapped(results_view))
            gtk_list_view_scroll_to(GTK_LIST_VIEW(results_view), cur_hit, GTK_LIST_SCROLL_NONE, nullptr);
        results_internal = false;
    } else {        // jenseits der aufgelisteten Treffer: keine falsche Zeile markiert lassen
        results_internal = true;
        gtk_single_selection_set_selected(results_sel, GTK_INVALID_LIST_POSITION);
        results_internal = false;
    }
}

void Win::search_ui() {
    std::string t;
    size_t n = hits.size();
    bool active = gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(searchbar));
    // Nach dem Neuladen läuft die Suche still noch einmal: die Anzeige bleibt stehen, bis das neue
    // Ergebnis da ist (sonst zuckt die Suchleiste bei jedem Übersetzen)
    if (searching && search_quiet && !stale_marks.empty()) return;
    if (searching) {
        t = S("Suche … %zu", n);
        if (idx && !idx->finished()) t += S(" · Index %d %%", (int)(100 * idx->progress()));
        if (!search_ui_timer)
            search_ui_timer = later(150, [this] {
                search_ui_timer = 0;
                search_ui();
            });
    } else if (n) {
        t = S("%d von %zu%s", cur_hit + 1, n, hits_capped ? "+" : "");
    } else if (active && *gtk_editable_get_text(GTK_EDITABLE(search_entry))) {
        t = "Keine Treffer";
    }
    // Sehr große Dokumente: ab einer Obergrenze wird der Text nicht mehr erfasst
    if (!searching && idx && idx->truncated_at() >= 0 && active && *gtk_editable_get_text(GTK_EDITABLE(search_entry)))
        t += S("%snur bis S. %d durchsucht", t.empty() ? "" : " · ", idx->truncated_at());
    gtk_label_set_text(GTK_LABEL(search_label), t.c_str());
    if (n == 0 && active && !searching && *gtk_editable_get_text(GTK_EDITABLE(search_entry)))
        gtk_widget_add_css_class(search_entry, "error");
    else
        gtk_widget_remove_css_class(search_entry, "error");
}

// ------------------------------------------------------------------ Dokument
void Win::remember_position() {
    if (!document) return;
    int page;
    double y;
    view->position(page, y);
    settings().set_position(document->path, page, y);
}

void Win::load(const std::string& path_in, const std::string& password) {
    char* canon = g_canonicalize_filename(path_in.c_str(), nullptr);
    std::string path = canon;
    g_free(canon);
    int gen = ++load_gen;
    drop_staged();
    cancel(reload_timer);
    bool was_dirty = document && document->dirty;
    opening = basename_of(path);
    update_title();
    background([path, password] { return open_document(path, password); }, [this, gen, path, was_dirty](Opened& o) {
        if (gen != load_gen) return;        // inzwischen wurde etwas anderes geöffnet
        opening.clear();
        if (!o.doc) {
            update_title();
            if (o.need_pw) ask_password(path);
            else error("Die Datei konnte nicht geöffnet werden", basename_of(path) + "\n" + o.err);
            return;
        }
        auto fin = [this, gen, o]() mutable {
            if (gen != load_gen) return;
            remember_position();
            settings().save();      // Lesepositionen nicht erst beim Beenden sichern
            install(o, false);
            char* uri = g_filename_to_uri(o.doc->path.c_str(), nullptr, nullptr);
            if (uri) gtk_recent_manager_add_item(gtk_recent_manager_get_default(), uri);
            g_free(uri);
        };
        // Während des Öffnens noch etwas angemerkt: nicht stillschweigend wegwerfen
        if (document && document->dirty && !was_dirty) {
            update_title();
            confirm_unsaved(fin);
        } else {
            fin();
        }
    });
}

Win::Opened Win::open_document(const std::string& path, const std::string& password) {
    Opened o;
    o.sig = sig_of(path);
    o.doc = Document::open(path, password, o.err, o.need_pw);
    if (o.doc) o.outline = o.doc->outline();
    return o;
}

void Win::ask_password(const std::string& path) {
    AdwDialog* d = adw_alert_dialog_new("Passwort erforderlich", ("„" + basename_of(path) + "“ ist verschlüsselt.").c_str());
    GtkWidget* entry = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(entry), TRUE);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(d), entry);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(d), "cancel", "Abbrechen", "open", "Öffnen", nullptr);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(d), "open");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(d), "cancel");
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(d), "open", ADW_RESPONSE_SUGGESTED);
    g_signal_connect(entry, "activate", G_CALLBACK(+[](GtkWidget*, gpointer dlg) {
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dlg), "open");
        adw_dialog_close(ADW_DIALOG(dlg));
    }), d);
    struct Ctx { Win* w; std::string path; GtkWidget* entry; };
    Ctx* c = new Ctx{this, path, entry};
    g_signal_connect_data(d, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* resp, gpointer data) {
        Ctx* c = (Ctx*)data;
        if (g_strcmp0(resp, "open") == 0) {
            std::string pw = gtk_editable_get_text(GTK_EDITABLE(c->entry));
            Win* w = c->w;
            std::string path = c->path;
            w->soon(0, [w, path, pw] { w->load(path, pw); });
        }
    }), c, [](gpointer data, GClosure*) { delete (Ctx*)data; }, (GConnectFlags)0);
    adw_dialog_present(d, window);
    gtk_widget_grab_focus(entry);
}

void Win::drop_staged() {
    if (staged && staged->r) staged->r->shutdown();
    staged.reset();
}

void Win::stage_reload(Opened& o, int gen) {
    drop_staged();
    auto st = std::make_shared<Staged>();
    st->o = o;
    st->gen = gen;
    std::vector<Want> wants;
    std::vector<DocView*> views = {view};
    if (gtk_widget_get_mapped(thumbs->widget)) views.push_back(thumbs);
    for (DocView* pv : {pres.slide, pres.cur, pres.next})
        if (pv && gtk_widget_get_mapped(pv->widget)) views.push_back(pv);
    for (DocView* v : views)
        for (TileKey k : v->visible_keys) {
            if (k.page >= o.doc->n) continue;
            k.ver = 0;      // ein frisch geöffnetes Dokument beginnt bei Fassung 0
            st->keys.push_back(k);
            wants.push_back(Want{k, (int)wants.size()});
        }
    if (wants.empty()) {
        install(o, true);
        return;
    }
    staged = st;
    std::weak_ptr<Staged> weak = st;
    st->r = Renderer::create(o.doc, [this, weak](const TileKey*) {
        auto st = weak.lock();
        if (!st || st != staged) return;
        for (auto& k : st->keys)
            if (!st->r->has(k)) return;
        soon(0, [this, st] { finish_reload(st); });     // nicht aus dem Rückruf des Renderers heraus umbauen
    });
    st->r->set_wanted(st.get(), std::move(wants));
    // Aufwendige Seiten: nicht ewig warten, dann eben mit Platzhaltern
    soon(1500, [this, st] { finish_reload(st); });
}

void Win::finish_reload(std::shared_ptr<Staged> st) {
    if (st != staged) return;       // schon gezeigt oder von einem neueren Stand überholt
    staged.reset();
    if (st->gen != load_gen || !document || (document->dirty && !st->o.edited)) {
        st->r->shutdown();
        return;
    }
    st->r->drop_view(st.get());
    install(st->o, true, st->r);
}

void Win::install(Opened& o, bool keep_position, std::shared_ptr<Renderer> ready) {
    std::shared_ptr<Document> d = o.doc;
    int page = 0;
    double y = 0;
    bool have_pos = false;
    if (keep_position && document) {
        view->position(page, y);
        have_pos = true;
    } else if (settings().position(d->path, page, y)) {
        have_pos = page < d->n;
    }
    bool same_file = document && document->path == d->path;
    int keep = keep_position ? cur_hit : -1;
    // (nach dem Umordnen von Seiten stünden die alten Markierungen und Kacheln an falscher Stelle)
    auto marks = keep_position && !o.edited ? std::move(hits_by_page) : decltype(hits_by_page)();
    cancel_search();
    reset_previews();
    if (rend) {
        rend->drop_view(view);
        rend->drop_view(thumbs);
        for (DocView* pv : {pres.slide, pres.cur, pres.next})
            if (pv) rend->drop_view(pv);
    }
    auto old_rend = rend;
    document = d;
    told_changed = false;
    shown_pct = -1;
#ifdef BOARSVIEW_TESTING
    gint64 t0 = g_get_monotonic_time();
    bool first = true;
#endif
    auto on_tile = [=, this](const TileKey* key) mutable {
#ifdef BOARSVIEW_TESTING
        if (first) {
            printf("erste Kachel nach %.1f ms\n", (g_get_monotonic_time() - t0) / 1000.0);
            fflush(stdout);
        }
        first = false;
#endif
        // nur die Ansichten neu zeichnen, die diese Zoomstufe zeigen (nicht bei jeder Kachel der
        // Hauptansicht auch Miniaturen und Vorschauen)
        for (DocView* v : all_views())
            if (v && (!key || key->zq == v->zq)) v->queue_draw();
    };
    if (ready) {
        rend = ready;
        rend->set_on_ready(on_tile);
    } else {
        rend = Renderer::create(d, on_tile);
    }
    if (old_rend) {
        if (same_file && !o.edited) rend->adopt(*old_rend);      // bis neu gerendert ist, bleibt das alte Bild stehen
        old_rend->shutdown();
    }
    if (idx) {      // der alte Index beendet seinen Thread; darauf nicht im Hauptthread warten
        idx->stop();
        std::thread([old = std::move(idx)]() mutable { old.reset(); }).detach();
    }
    idx = std::make_shared<SearchIndex>(d);
    if (!same_file || o.edited) {
        back_stack.clear();
        fwd_stack.clear();
    }
    if (!o.edited) {        // andere Datei oder neuer Stand von der Platte: frühere Stände gelten nicht mehr
        undo_docs.clear();
        page_sel.clear();
        sel_anchor = -1;
    }
    edit_ui();
    active_view = nullptr;
    shown_page = -1;
    view->document_changed(keep_position && same_file);
    thumbs->document_changed(keep_position && same_file);
    if (pres.on) {      // während der Präsentation neu geladen: Folie beibehalten
        for (DocView* pv : {pres.slide, pres.cur, pres.next})
            if (pv) pv->document_changed();
        int keep = std::min(pres.page, d->n - 1);
        pres.page = -1;
        present_go(keep);
    }
    if (have_pos) view->scroll_to(std::min(page, d->n - 1), y);
    gtk_stack_set_visible_child_name(GTK_STACK(content_stack), "doc");
    auto differs = [&] {
        if (o.outline.size() != outline.size()) return true;
        for (size_t i = 0; i < outline.size(); i++)
            if (o.outline[i].title != outline[i].title || o.outline[i].depth != outline[i].depth ||
                o.outline[i].page != outline[i].page) return true;
        return false;
    };
    bool rebuild = !same_file || differs();
    outline = std::move(o.outline);     // die Sprungziele immer übernehmen
    if (rebuild) fill_outline();        // den Baum nur neu aufbauen, wenn er anders aussieht
    update_title();
    update_page_ui();
    update_zoom_ui();
    watch_file();
    if (o.sig.ok) file_sig = o.sig;     // was sich seit dem Lesen geändert hat, soll die Prüfung noch bemerken
    hits_by_page = std::move(marks);    // bleiben sichtbar, bis die Suche die Seite neu hat
    cur_hit = keep;     // (start_search merkt sich beides und leert die Trefferliste)
    start_search(keep_position, keep);    // läuft eine Suche, auf dem neuen Dokument wiederholen
    if (!keep_position) gtk_widget_grab_focus(view->widget);    // beim Neuladen nicht aus dem Suchfeld reißen
}

// Datei auf der Platte geändert (LaTeX/Typst hat neu übersetzt): neu laden, Position behalten.
void Win::watch_file() {
    if (monitor) {
        g_file_monitor_cancel(monitor);
        g_clear_object(&monitor);
    }
    if (!document) return;
    // Zusätzlich einmal je Sekunde Änderungszeit und Größe prüfen: Benachrichtigungen kommen nicht
    // überall an (Flatpak-Dokumenten-Portal, Netzlaufwerke).
    file_sig = read_sig();
    if (!poll_timer)
        poll_timer = g_timeout_add_seconds(1, [](gpointer d) -> gboolean {
            Win* w = (Win*)d;
            if (!w->document) return G_SOURCE_CONTINUE;
            FileSig now = w->read_sig();
            if (!now.ok || now == w->file_sig) return G_SOURCE_CONTINUE;   // fehlt gerade: abwarten
            if (w->schedule_reload()) w->file_sig = now;
            return G_SOURCE_CONTINUE;
        }, this);
    GFile* f = g_file_new_for_path(document->path.c_str());
    monitor = g_getenv("BOARSVIEW_NO_MONITOR") ? nullptr : g_file_monitor_file(f, G_FILE_MONITOR_NONE, nullptr, nullptr);
    g_object_unref(f);
    if (!monitor) return;
    on(monitor, "changed", [this] { schedule_reload(); });
}

Win::FileSig Win::read_sig() {
    return document ? sig_of(document->path) : FileSig();
}

Win::FileSig Win::sig_of(const std::string& path) {
    FileSig f;
    GStatBuf st;
    if (g_stat(path.c_str(), &st) == 0) {
        f.ok = true;
        f.mtime_ns = (gint64)st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec;
        f.size = st.st_size;
        f.inode = st.st_ino;
    }
    return f;
}

bool Win::schedule_reload() {
    if (g_get_monotonic_time() < ignore_monitor_until) return false;
    cancel(reload_timer);
    reload_tries = 0;
    reload_timer = later(400, [this] {
        reload_timer = 0;
        try_reload();
    });
    return true;
}

void Win::try_reload(bool by_user) {
    if (!document) return;
    if (document->dirty) {      // eigene Änderungen nicht überschreiben
        if (by_user || !told_changed) toast("Nicht neu geladen: Es gibt ungespeicherte Anmerkungen");
        told_changed = true;
        return;
    }
    if (!opening.empty()) return;       // es wird gerade eine andere Datei geöffnet: die gewinnt
    int gen = ++load_gen;
    background([path = document->path, pw = document->password] { return open_document(path, pw); },
               [this, gen, by_user](Opened& o) {
        if (gen != load_gen || !document) return;
        if (!o.doc) {       // wird vielleicht gerade geschrieben: gleich noch einmal versuchen
            if (++reload_tries < 8 && !reload_timer)
                reload_timer = later(500, [this, by_user] {
                    reload_timer = 0;
                    try_reload(by_user);
                });
            else if (by_user) toast("Die Datei lässt sich gerade nicht lesen");
            return;
        }
        if (document->dirty) return;        // inzwischen angemerkt: nicht überschreiben
#ifdef BOARSVIEW_TESTING
        printf("neu geladen: %d Seiten\n", o.doc->n);
        fflush(stdout);
#endif
        stage_reload(o, gen);
    });
}

// Gespeichert wird im Hintergrund. then läuft nur, wenn es gelungen ist (oder nichts zu speichern war).
void Win::save(Fn then) {
    if (!document || !document->dirty) {
        if (then) then();
        return;
    }
    if (then) after_save.push_back(std::move(then));
    if (saving) return;
    saving = true;
    doc_busy++;
    ignore_monitor_until = G_MAXINT64;      // währenddessen keine Meldungen über unser eigenes Schreiben
    struct Res { bool ok; std::string err; };
    background([d = document] {
        Res r;
        r.ok = d->save("", r.err);
        return r;
    }, [this, d = document](Res& r) {
        saving = false;
        doc_busy--;
        close_asked = false;
        auto waiting = std::move(after_save);
        after_save.clear();
        if (!r.ok) {
            ignore_monitor_until = 0;
            error("Die Datei konnte nicht gespeichert werden", r.err);
            return;
        }
        ignore_monitor_until = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
        if (d == document) {
            file_sig = read_sig();
            undo_docs.clear();      // die früheren Stände passen nicht mehr zur Datei
            edit_ui();
            update_title();
            toast("Gespeichert");
        }
        for (auto& f : waiting) {       // einer davon kann das Fenster schließen
            auto a = alive;
            f();
            if (!*a) break;
        }
    });
}

// Solange gespeichert wird, hält der Hintergrund-Thread das Dokument fest: Änderungen würden die
// Oberfläche so lange anhalten.
bool Win::busy_saving() {
    if (doc_busy > 0) toast("Das Dokument wird gerade gespeichert …");
    return doc_busy > 0;
}

void Win::save_copy() {
    if (!document || !document->is_pdf) return;
    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_initial_name(dlg, basename_of(document->path).c_str());
    gtk_file_dialog_save(dlg, GTK_WINDOW(window), nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        Win* w = (Win*)data;
        GFile* f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, nullptr);
        if (!f) return;
        char* path = g_file_get_path(f);
        if (path && w->document) {
            if (path == w->document->path) {
                w->save();
            } else {
                struct Res { bool ok; std::string err; };
                w->doc_busy++;
                w->background([d = w->document, p = std::string(path)] {
                    Res r;
                    r.ok = d->save(p, r.err);
                    return r;
                }, [w](Res& r) {
                    w->doc_busy--;
                    if (!r.ok) w->error("Die Kopie konnte nicht gespeichert werden", r.err);
                    else w->toast("Kopie gespeichert");
                });
            }
        }
        g_free(path);
        g_object_unref(f);
    }, this);
    g_object_unref(dlg);
}

// Drucken: Die PDF-Datei geht unverändert (als Vektorgrafik) an das Drucksystem; Seitenbereich,
// Skalierung usw. stellt der Druckdialog ein. Mit ungespeicherten Anmerkungen wird eine
// temporäre Kopie gedruckt, damit sie auf dem Ausdruck erscheinen.
void Win::print() {
    if (!document) return;
    if (!document->is_pdf) {
        error("Drucken ist nur für PDF-Dateien möglich", "");
        return;
    }
    if (!document->dirty) {
        print_file(document->path, false);
        return;
    }
    std::string dir = std::string(g_get_user_cache_dir()) + "/boars-view";
    g_mkdir_with_parents(dir.c_str(), 0700);
    static int job = 0;     // je Auftrag eine eigene Datei: ein früherer wird evtl. noch gelesen
    std::string path = dir + S("/druck-%d-%d.pdf", (int)getpid(), ++job);
    print_temps.push_back(path);
    struct Res { bool ok; std::string err; };
    doc_busy++;
    background([d = document, path] {
        Res r;
        r.ok = d->save(path, r.err);
        return r;
    }, [this, path](Res& r) {
        doc_busy--;
        if (r.ok) print_file(path, true);
        else error("Das Dokument konnte nicht zum Drucken vorbereitet werden", r.err);
    });
}

void Win::print_file(const std::string& path, bool temp) {
    if (!document) return;
    GtkPrintDialog* dlg = gtk_print_dialog_new();
    gtk_print_dialog_set_title(dlg, ("Drucken – " + basename_of(document->path)).c_str());
    gtk_print_dialog_set_modal(dlg, TRUE);
    GFile* f = g_file_new_for_path(path.c_str());
    struct Ctx { Win* w; std::string path; bool temp; std::shared_ptr<bool> alive; };
    hold(true);
    gtk_print_dialog_print_file(dlg, GTK_WINDOW(window), nullptr, f, nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        Ctx* c = (Ctx*)data;
        GError* e = nullptr;
        bool ok = gtk_print_dialog_print_file_finish(GTK_PRINT_DIALOG(src), res, &e);
        if (*c->alive) {
            c->w->hold(false);
            if (ok) c->w->toast("Druckauftrag gesendet");
            else if (e && !g_error_matches(e, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
                     !g_error_matches(e, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_CANCELLED))
                c->w->error("Drucken fehlgeschlagen", e->message);
        }
        g_clear_error(&e);
        if (c->temp) {      // das Drucksystem liest die Datei evtl. noch: erst später löschen
            std::string p = c->path;
            later(ok ? 120000 : 0, [p] { g_remove(p.c_str()); });
        }
        delete c;
    }, new Ctx{this, path, temp, alive});
    g_object_unref(f);
    g_object_unref(dlg);
}

void Win::confirm_unsaved(Fn then) {
    if (!document || !document->dirty) {
        then();
        return;
    }
    if (saving) {       // wird schon gespeichert: danach weitermachen, ohne zu fragen
        after_save.push_back(std::move(then));
        return;
    }
    AdwDialog* d = adw_alert_dialog_new(("Änderungen an „" + basename_of(document->path) + "“ speichern?").c_str(),
                                        "Nicht gespeicherte Markierungen und Anmerkungen gehen sonst verloren.");
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(d), "cancel", "Abbrechen", "discard", "Verwerfen", "save", "Speichern", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(d), "discard", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(d), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(d), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(d), "cancel");
    struct Ctx { Win* w; Fn then; };
    g_signal_connect_data(d, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* resp, gpointer data) {
        Ctx* c = (Ctx*)data;
        Win* w = c->w;
        Fn then = c->then;
        w->close_asked = false;     // bei „Abbrechen“ darf erneut gefragt werden
        if (g_strcmp0(resp, "save") == 0) {
            w->save(then);
        } else if (g_strcmp0(resp, "discard") == 0) {
            w->soon(0, then);     // verworfen wird erst, wenn wirklich eine andere Datei geladen oder geschlossen wird
        }
    }), new Ctx{this, std::move(then)}, [](gpointer data, GClosure*) { delete (Ctx*)data; }, (GConnectFlags)0);
    adw_dialog_present(d, window);
}

void Win::open_dialog() {
    GtkFileDialog* dlg = gtk_file_dialog_new();
    GtkFileFilter* flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, "Dokumente (PDF, XPS, EPUB, CBZ)");
    gtk_file_filter_add_mime_type(flt, "application/pdf");
    for (const char* pat : {"*.pdf", "*.PDF", "*.xps", "*.oxps", "*.epub", "*.cbz", "*.fb2", "*.mobi"}) gtk_file_filter_add_pattern(flt, pat);
    GListStore* store = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(store, flt);
    gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(store));
    if (document) {
        char* dir = g_path_get_dirname(document->path.c_str());
        GFile* f = g_file_new_for_path(dir);
        gtk_file_dialog_set_initial_folder(dlg, f);
        g_object_unref(f);
        g_free(dir);
    }
    gtk_file_dialog_open(dlg, GTK_WINDOW(window), nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        Win* w = (Win*)data;
        GFile* f = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, nullptr);
        if (!f) return;     // abgebrochen
        char* path = g_file_get_path(f);
        if (path) w->load(path);
        g_free(path);
        g_object_unref(f);
    }, this);
    g_object_unref(store);
    g_object_unref(flt);
    g_object_unref(dlg);
}

// ------------------------------------------------------------------ Seiten bearbeiten
void Win::thumb_clicked(int page, GdkModifierType mods, bool release) {
    if (!edit_mode) {
        if (!release) soon(0, [this, page] { go(page, 0); });
        return;
    }
    bool ctrl = mods & GDK_CONTROL_MASK, shift = mods & GDK_SHIFT_MASK;
    if (release) {      // Klick auf eine von mehreren ausgewählten Seiten: erst beim Loslassen nur diese
        if (!ctrl && !shift && page_sel.count(page) && page_sel.size() > 1) page_sel = {page};
    } else if (ctrl) {
        if (!page_sel.erase(page)) page_sel.insert(page);
        sel_anchor = page;
    } else if (shift && sel_anchor >= 0) {
        page_sel.clear();
        for (int p = std::min(sel_anchor, page); p <= std::max(sel_anchor, page); p++) page_sel.insert(p);
    } else {
        if (!page_sel.count(page)) page_sel = {page};      // (eine Mehrfachauswahl bleibt zum Ziehen stehen)
        sel_anchor = page;
        soon(0, [this, page] { go(page, 0); });
    }
    edit_ui();
    thumbs->queue_draw();
}

std::vector<int> Win::edit_targets() {
    std::vector<int> v;
    if (!document) return v;
    for (int p : page_sel)
        if (p >= 0 && p < document->n) v.push_back(p);
    if (v.empty()) v.push_back(view->current_page());
    return v;
}

void Win::edit_ui() {
    if (!edit_bar) return;
    std::string t;
    std::vector<int> v;
    for (int p : page_sel)
        if (document && p < document->n) v.push_back(p);
    if (!document) t = "";
    else if (v.empty()) t = S("Seite %d (in der Seitenleiste lassen sich mehrere auswählen)", view->current_page() + 1);
    else if (v.size() == 1) t = S("Seite %d ausgewählt", v[0] + 1);
    else if (v.back() - v.front() + 1 == (int)v.size()) t = S("Seiten %d–%d ausgewählt", v.front() + 1, v.back() + 1);
    else t = S("%zu Seiten ausgewählt", v.size());
    gtk_label_set_text(GTK_LABEL(edit_label), t.c_str());
    gtk_widget_set_sensitive(undo_btn, !undo_docs.empty() && !editing);
}

void Win::set_edit_mode(bool on_) {
    edit_mode = on_;
    thumbs->edit_mode = on_;
    gtk_revealer_set_reveal_child(GTK_REVEALER(edit_bar), on_);
    if (on_) {      // die Auswahl geschieht in den Miniaturen
        adw_overlay_split_view_set_show_sidebar(split, TRUE);
        gtk_stack_set_visible_child_name(GTK_STACK(side_stack), "pages");
        if (document && !document->is_pdf) toast("Seiten lassen sich nur in PDF-Dateien bearbeiten");
    } else {
        page_sel.clear();
    }
    edit_ui();
    thumbs->queue_draw();
}

// Zeigt einen bearbeiteten (oder früheren) Stand an, ohne dass die Ansicht flackert
void Win::show_document(std::shared_ptr<Document> d, std::set<int> sel) {
    Opened o;
    o.doc = d;
    o.outline = d->outline();
    o.edited = true;
    page_sel = std::move(sel);
    sel_anchor = page_sel.empty() ? -1 : *page_sel.begin();
    int gen = ++load_gen;
    cancel(reload_timer);
    stage_reload(o, gen);
    edit_ui();
}

void Win::apply_pages(PageOp op, std::function<std::set<int>(int added)> new_sel, const char* what) {
    if (!document || editing) return;
    if (!document->is_pdf) {
        toast("Seiten lassen sich nur in PDF-Dateien bearbeiten");
        return;
    }
    if (busy_saving()) return;
    if (!opening.empty()) return;
    editing = true;
    edit_ui();
    struct Res { std::shared_ptr<Document> doc; std::string err; int added = 0; };
    std::string title_ = what;
    background([d = document, op] {
        Res r;
        r.doc = d->with_pages(op, r.err, &r.added);
        return r;
    }, [this, d = document, new_sel, title_](Res& r) {
        editing = false;
        if (d != document) {        // inzwischen etwas anderes geöffnet
            edit_ui();
            return;
        }
        if (!r.doc) {
            edit_ui();
            error(title_ + " ist fehlgeschlagen", r.err);
            return;
        }
        undo_docs.push_back(document);
        if (undo_docs.size() > 30) undo_docs.erase(undo_docs.begin());
        show_document(r.doc, new_sel ? new_sel(r.added) : std::set<int>());
    });
}

void Win::rotate_pages(int degrees) {
    PageOp op;
    op.kind = PageOp::Rotate;
    op.pages = edit_targets();
    op.degrees = degrees;
    std::set<int> keep = page_sel;
    apply_pages(op, [keep](int) { return keep; }, "Drehen");
}

void Win::delete_pages() {
    if (!document) return;
    std::vector<int> gone = edit_targets();
    if ((int)gone.size() >= document->n) {
        toast("Ein Dokument braucht mindestens eine Seite");
        return;
    }
    PageOp op;
    op.kind = PageOp::Arrange;
    for (int p = 0; p < document->n; p++)
        if (!std::binary_search(gone.begin(), gone.end(), p)) op.pages.push_back(p);
    apply_pages(op, nullptr, "Löschen");
}

// Die ausgewählten Seiten vor die Seite `before` setzen (Nummer im jetzigen Dokument; n: ans Ende)
void Win::thumbs_dropped(int before) {
    if (!document || !edit_mode) return;
    std::vector<int> sel = edit_targets();
    if (page_sel.empty()) return;
    PageOp op;
    op.kind = PageOp::Arrange;
    int first_new = 0;
    for (int p = 0; p < document->n; p++) {
        if (p == before) {
            first_new = (int)op.pages.size();
            op.pages.insert(op.pages.end(), sel.begin(), sel.end());
        }
        if (!std::binary_search(sel.begin(), sel.end(), p)) op.pages.push_back(p);
    }
    if (before >= document->n) {
        first_new = (int)op.pages.size();
        op.pages.insert(op.pages.end(), sel.begin(), sel.end());
    }
    bool same = true;
    for (int i = 0; i < (int)op.pages.size(); i++) same = same && op.pages[i] == i;
    if (same) return;
    std::set<int> ns;
    for (int i = 0; i < (int)sel.size(); i++) ns.insert(first_new + i);
    apply_pages(op, [ns](int) { return ns; }, "Verschieben");
}

void Win::move_pages(int dir) {
    if (!document) return;
    std::vector<int> sel = edit_targets();
    int n = document->n;
    std::vector<int> order(n);
    for (int i = 0; i < n; i++) order[i] = i;
    std::vector<char> is_sel(n, 0);
    for (int p : sel) is_sel[p] = 1;
    bool moved = false;
    if (dir < 0) {
        for (int i = 1; i < n; i++)
            if (is_sel[i] && !is_sel[i - 1]) {
                std::swap(order[i], order[i - 1]);
                std::swap(is_sel[i], is_sel[i - 1]);
                moved = true;
            }
    } else {
        for (int i = n - 2; i >= 0; i--)
            if (is_sel[i] && !is_sel[i + 1]) {
                std::swap(order[i], order[i + 1]);
                std::swap(is_sel[i], is_sel[i + 1]);
                moved = true;
            }
    }
    if (!moved) return;
    PageOp op;
    op.kind = PageOp::Arrange;
    op.pages = order;
    std::set<int> ns;
    for (int i = 0; i < n; i++)
        if (is_sel[i]) ns.insert(i);
    apply_pages(op, [ns](int) { return ns; }, "Verschieben");
    // mit der Seite mitgehen
    int target = *ns.begin();
    soon(0, [this, target] { if (document && target < document->n && page_sel.empty()) go(target, 0, NAN, false); });
}

void Win::insert_pages() {
    if (!document || !document->is_pdf) return;
    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Seiten einfügen aus …");
    GtkFileFilter* flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, "PDF-Dateien und Bilder");
    gtk_file_filter_add_mime_type(flt, "application/pdf");
    gtk_file_filter_add_mime_type(flt, "image/png");
    gtk_file_filter_add_mime_type(flt, "image/jpeg");
    for (const char* pat : {"*.pdf", "*.PDF", "*.png", "*.PNG", "*.jpg", "*.JPG", "*.jpeg", "*.JPEG", "*.gif", "*.bmp", "*.tif", "*.tiff"})
        gtk_file_filter_add_pattern(flt, pat);
    GListStore* store = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(store, flt);
    gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(store));
    char* dir = g_path_get_dirname(document->path.c_str());
    GFile* df = g_file_new_for_path(dir);
    gtk_file_dialog_set_initial_folder(dlg, df);
    g_object_unref(df);
    g_free(dir);
    gtk_file_dialog_open_multiple(dlg, GTK_WINDOW(window), nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        Win* w = (Win*)data;
        GListModel* files = gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(src), res, nullptr);
        if (!files) return;     // abgebrochen
        std::vector<std::string> paths;
        for (guint i = 0; i < g_list_model_get_n_items(files); i++) {
            GFile* f = G_FILE(g_list_model_get_item(files, i));
            char* p = g_file_get_path(f);
            if (p) paths.push_back(p);
            g_free(p);
            g_object_unref(f);
        }
        g_object_unref(files);
        w->insert_files(paths);
    }, this);
    g_object_unref(store);
    g_object_unref(flt);
    g_object_unref(dlg);
}

// Eingefügt wird hinter der Auswahl (ohne Auswahl: hinter der aktuellen Seite)
void Win::insert_files(const std::vector<std::string>& paths) {
    if (!document || paths.empty()) return;
    PageOp op;
    op.kind = PageOp::Insert;
    op.at = edit_targets().back() + 1;
    op.files = paths;
    int at = op.at;
    apply_pages(op, [at](int added) {
        std::set<int> ns;
        for (int i = 0; i < added; i++) ns.insert(at + i);
        return ns;
    }, "Einfügen");
}

void Win::export_pages() {
    if (!document || !document->is_pdf) return;
    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Ausgewählte Seiten speichern als …");
    std::string name = basename_of(document->path);
    size_t dot = name.rfind('.');
    if (dot != std::string::npos) name.resize(dot);
    std::vector<int> v = edit_targets();
    name += v.size() == 1 ? S("-S%d.pdf", v[0] + 1) : S("-S%d-%d.pdf", v.front() + 1, v.back() + 1);
    gtk_file_dialog_set_initial_name(dlg, name.c_str());
    gtk_file_dialog_save(dlg, GTK_WINDOW(window), nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        Win* w = (Win*)data;
        GFile* f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, nullptr);
        if (!f) return;
        char* path = g_file_get_path(f);
        if (path) w->export_to(path);
        g_free(path);
        g_object_unref(f);
    }, this);
    g_object_unref(dlg);
}

void Win::export_to(const std::string& path) {
    if (!document) return;
    if (path == document->path) {
        toast("Bitte einen anderen Namen wählen als den der geöffneten Datei");
        return;
    }
    struct Res { bool ok; std::string err; };
    doc_busy++;
    size_t count = edit_targets().size();
    background([d = document, pages = edit_targets(), path] {
        Res r;
        r.ok = d->export_pages(pages, path, r.err);
        return r;
    }, [this, count](Res& r) {
        doc_busy--;
        if (!r.ok) error("Die Seiten konnten nicht gespeichert werden", r.err);
        else toast(count == 1 ? "Seite gespeichert" : S("%zu Seiten gespeichert", count));
    });
}

void Win::undo_pages() {
    if (undo_docs.empty() || editing || !document || busy_saving()) return;
    auto d = undo_docs.back();
    undo_docs.pop_back();
    show_document(d, {});
}

GtkWidget* Win::build_edit_bar() {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(box, "toolbar");
    auto button = [&](const char* icon, const char* label, const char* tip, Fn f) {
        GtkWidget* b = gtk_button_new();
        GtkWidget* c = adw_button_content_new();
        adw_button_content_set_icon_name(ADW_BUTTON_CONTENT(c), icon);
        adw_button_content_set_label(ADW_BUTTON_CONTENT(c), label);
        gtk_button_set_child(GTK_BUTTON(b), c);
        gtk_widget_set_tooltip_text(b, tip);
        gtk_widget_set_focus_on_click(b, FALSE);
        on(b, "clicked", std::move(f));
        gtk_box_append(GTK_BOX(box), b);
        return b;
    };
    auto gap = [&] { gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL)); };
    button("object-rotate-left-symbolic", "", "Nach links drehen", [this] { rotate_pages(-90); });
    button("object-rotate-right-symbolic", "", "Nach rechts drehen", [this] { rotate_pages(90); });
    gap();
    button("go-up-symbolic", "", "Eine Stelle nach vorn (oder in der Seitenleiste ziehen)", [this] { move_pages(-1); });
    button("go-down-symbolic", "", "Eine Stelle nach hinten", [this] { move_pages(1); });
    gap();
    button("list-add-symbolic", "Einfügen …", "Seiten aus PDF-Dateien oder Bilder hinter der Auswahl einfügen", [this] { insert_pages(); });
    button("document-save-as-symbolic", "Herauslösen …", "Die ausgewählten Seiten als eigene PDF-Datei speichern", [this] { export_pages(); });
    button("user-trash-symbolic", "Löschen", "Die ausgewählten Seiten entfernen", [this] { delete_pages(); });
    gap();
    undo_btn = button("edit-undo-symbolic", "", "Letzte Änderung an den Seiten zurücknehmen", [this] { undo_pages(); });
    edit_label = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(edit_label), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(edit_label), 0);
    gtk_widget_set_hexpand(edit_label, TRUE);
    gtk_widget_add_css_class(edit_label, "dim-label");
    gtk_widget_set_margin_start(edit_label, 6);
    gtk_box_append(GTK_BOX(box), edit_label);
    edit_bar = gtk_revealer_new();
    gtk_revealer_set_child(GTK_REVEALER(edit_bar), box);
    gtk_revealer_set_reveal_child(GTK_REVEALER(edit_bar), FALSE);
    return edit_bar;
}

// ------------------------------------------------------------------ Gliederung
static GListModel* outline_model(Win* w, const std::vector<int>& ids) {
    if (ids.empty()) return nullptr;
    GListStore* store = g_list_store_new(GTK_TYPE_STRING_OBJECT);
    for (int i : ids) {
        GtkStringObject* o = gtk_string_object_new(w->outline[i].title.c_str());
        g_object_set_data(G_OBJECT(o), "i", GINT_TO_POINTER(i + 1));
        g_list_store_append(store, o);
        g_object_unref(o);
    }
    return G_LIST_MODEL(store);
}

void Win::fill_outline() {
    outline_kids.assign(outline.size() + 1, {});
    std::vector<int> parents;       // Index des letzten Eintrags je Tiefe
    for (size_t i = 0; i < outline.size(); i++) {
        int dp = std::min(outline[i].depth, (int)parents.size());
        parents.resize(dp);
        outline_kids[dp == 0 ? 0 : parents[dp - 1] + 1].push_back((int)i);
        parents.push_back((int)i);
    }
    GListModel* root = outline_model(this, outline_kids[0]);
    if (!root) root = G_LIST_MODEL(g_list_store_new(GTK_TYPE_STRING_OBJECT));
    GtkTreeListModel* tree = gtk_tree_list_model_new(root, FALSE, outline.size() <= 40, [](gpointer item, gpointer data) -> GListModel* {
        Win* w = (Win*)data;
        int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(item), "i"));
        return i > 0 && i < (int)w->outline_kids.size() ? outline_model(w, w->outline_kids[i]) : nullptr;
    }, this, nullptr);
    GtkSingleSelection* sel = gtk_single_selection_new(G_LIST_MODEL(tree));
    gtk_single_selection_set_autoselect(sel, FALSE);
    gtk_single_selection_set_can_unselect(sel, TRUE);
    gtk_single_selection_set_selected(sel, GTK_INVALID_LIST_POSITION);
    gtk_list_view_set_model(GTK_LIST_VIEW(outline_view), GTK_SELECTION_MODEL(sel));
    g_object_unref(sel);
    gtk_widget_set_visible(outline_empty, outline.empty());
    gtk_widget_set_visible(gtk_widget_get_parent(outline_view), !outline.empty());
}

// ------------------------------------------------------------------ Kontextmenü, Anmerkungen, Bilder
void Win::content_changed() {
    update_title();
    for (auto* v : all_views()) v->refresh();
}

void Win::highlight_selection(DocView* v, int type, const float rgb[3]) {
    if (!v->has_selection() || !document || busy_saving()) return;
    SelPos a, b;
    v->selection_bounds(a, b);
    std::string err;
    bool ok = true;
    for (int p = a.page; p <= b.page && ok; p++) {
        std::vector<Rect> rects = v->selection_rects(p);
        if (!rects.empty()) ok = document->add_markup(p, type, rects, rgb, err);
    }
    v->clear_selection();
    if (!ok) error("Die Markierung konnte nicht angelegt werden", err);
    content_changed();
}

void Win::context_menu(DocView* v, double x, double y) {
    int page = 0;
    float px = 0, py = 0;
    bool on_page = v->locate(x, y, page, px, py, false);
    auto pd = on_page ? v->page_data(page) : nullptr;        // die Seite ist sichtbar, also geladen: nicht warten
    const Link* link = pd ? pd->link_at(px, py) : nullptr;
    const Annot* annot_ptr = pd ? pd->annot_at(px, py) : nullptr;
    bool has_annot = annot_ptr != nullptr;
    Annot annot = has_annot ? *annot_ptr : Annot{};
    std::string uri = link && link->external ? link->uri : "";
    bool image = on_page && !doc_busy && document->image_at(page, px, py, nullptr);    // nicht auf ein laufendes Speichern warten

    GtkWidget* pop = gtk_popover_new();
    gtk_popover_set_has_arrow(GTK_POPOVER(pop), FALSE);
    gtk_widget_set_halign(pop, GTK_ALIGN_START);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(box, "bv-menu");
    gtk_popover_set_child(GTK_POPOVER(pop), box);
    gtk_widget_add_css_class(pop, "menu");

    auto item = [&](const std::string& label, Fn f) {
        GtkWidget* b = gtk_button_new_with_label(label.c_str());
        gtk_widget_add_css_class(b, "flat");
        gtk_label_set_xalign(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(b))), 0);
        on(b, "clicked", [pop, f] {
            gtk_popover_popdown(GTK_POPOVER(pop));
            later(0, f);
        });
        gtk_box_append(GTK_BOX(box), b);
    };
    auto separator = [&] {
        if (gtk_widget_get_first_child(box) && !GTK_IS_SEPARATOR(gtk_widget_get_last_child(box)))
            gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    };
    bool sel = v->has_selection();
    bool can_edit = document->can_annotate();
    if (sel) item("Kopieren", [this, v] { if (depth(v) >= 0) copy_selection(v); });
    item("Alles auswählen", [this, v] { if (depth(v) >= 0) v->select_all(); });
    if (sel) item("Auswahl suchen", [this, v] {
        if (depth(v) < 0) return;
        active_view = v;
        open_search();
    });
    if (!uri.empty()) {
        separator();
        item("Link-Adresse kopieren", [this, uri] { gdk_clipboard_set_text(gtk_widget_get_clipboard(window), uri.c_str()); });
    }
    if (sel && can_edit) {
        separator();
        for (auto& c : HIGHLIGHT_COLORS) {
            const float* rgb = c.rgb;
            item(std::string("Markieren: ") + c.name, [this, v, rgb] { if (depth(v) >= 0) highlight_selection(v, PDF_ANNOT_HIGHLIGHT, rgb); });
        }
        static const float red[3] = {0.9f, 0.15f, 0.15f};
        item("Unterstreichen", [this, v] { if (depth(v) >= 0) highlight_selection(v, PDF_ANNOT_UNDERLINE, red); });
        item("Durchstreichen", [this, v] { if (depth(v) >= 0) highlight_selection(v, PDF_ANNOT_STRIKE_OUT, red); });
    }
    if (can_edit && on_page) {
        separator();
        if (has_annot) {
            item(annot.type == PDF_ANNOT_TEXT ? "Notiz bearbeiten …" : "Kommentar bearbeiten …",
                 [this, v, page, annot] { if (depth(v) >= 0) edit_note(v, page, annot); });
            item(annot.markup() ? "Markierung entfernen" : "Anmerkung entfernen", [this, page, annot] {
                std::string err;
                if (busy_saving()) return;
                if (!document->delete_annot(page, annot.num, err)) error("Die Anmerkung konnte nicht entfernt werden", err);
                content_changed();
            });
        }
        item("Notiz hinzufügen …", [this, v, page, px, py] {
            if (depth(v) < 0) return;
            Annot a;
            a.num = 0;
            a.type = PDF_ANNOT_TEXT;
            a.r = Rect{px, py, px + 20, py + 20};
            edit_note(v, page, a);
        });
    }
    if (image) {
        separator();
        item("Bild speichern …", [this, page, px, py] { save_image(page, px, py, false); });
        item("Bild kopieren", [this, page, px, py] { save_image(page, px, py, true); });
    }

    g_object_ref_sink(pop);
    gtk_widget_set_parent(pop, v->widget);
    GdkRectangle r = {(int)x, (int)y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(pop), &r);
    hold(true);     // Vorschauen bleiben offen, solange das Menü offen ist
    on(pop, "closed", [this, pop] {
        hold(false);
        later(0, [pop] { if (gtk_widget_get_parent(pop)) gtk_widget_unparent(pop); g_object_unref(pop); });
    });
    gtk_popover_popup(GTK_POPOVER(pop));
}

// Kleines Popover zum Bearbeiten einer Notiz. Geschrieben wird erst beim Schließen: neue Notiz
// nur mit Text, bestehende bei geändertem Text; „Löschen“ entfernt sie.
void Win::edit_note(DocView* v, int page, const Annot& annot) {
    struct State { bool deleted = false; };
    auto st = std::make_shared<State>();
    bool can_edit = document && document->can_annotate();
    GtkWidget* tv = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), can_edit);
    set_margins(tv, 0);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), annot.text.c_str(), -1);
    GtkWidget* sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(sw), 300);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 130);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), tv);
    gtk_widget_add_css_class(sw, "card");
    gtk_widget_set_overflow(sw, GTK_OVERFLOW_HIDDEN);
    GtkWidget* del = gtk_button_new_with_label("Löschen");
    gtk_widget_add_css_class(del, "destructive-action");
    gtk_widget_set_sensitive(del, annot.num != 0 && can_edit);
    GtkWidget* done = gtk_button_new_with_label("Fertig");
    gtk_widget_add_css_class(done, "suggested-action");
    GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(row, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(row), del);
    gtk_box_append(GTK_BOX(row), done);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    set_margins(box, 6);
    gtk_box_append(GTK_BOX(box), sw);
    gtk_box_append(GTK_BOX(box), row);

    GtkWidget* pop = gtk_popover_new();
    gtk_popover_set_child(GTK_POPOVER(pop), box);
    g_object_ref_sink(pop);
    gtk_widget_set_parent(pop, v->widget);
    Size sz = document->size(page);
    double kx = v->lw[page] / sz.w, ky = v->lh[page] / sz.h;
    double X = v->page_x(page), Y = v->tops[page] - gtk_adjustment_get_value(v->vadj);
    GdkRectangle r = {(int)(X + annot.r.x0 * kx), (int)(Y + annot.r.y0 * ky),
                      std::max(1, (int)(annot.r.w() * kx)), std::max(1, (int)(annot.r.h() * ky))};
    gtk_popover_set_pointing_to(GTK_POPOVER(pop), &r);
    hold(true);
    on(del, "clicked", [st, pop] {
        st->deleted = true;
        gtk_popover_popdown(GTK_POPOVER(pop));
    });
    on(done, "clicked", [pop] { gtk_popover_popdown(GTK_POPOVER(pop)); });
    Annot a = annot;
    on(pop, "closed", [this, pop, tv, st, a, page, can_edit] {
        GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
        GtkTextIter s, e;
        gtk_text_buffer_get_bounds(buf, &s, &e);
        char* raw = gtk_text_buffer_get_text(buf, &s, &e, FALSE);
        std::string text = raw;
        g_free(raw);
        hold(false);
        later(0, [pop] { if (gtk_widget_get_parent(pop)) gtk_widget_unparent(pop); g_object_unref(pop); });
        if (!can_edit || !document) return;     // läuft gerade ein Speichern, wartet die Änderung kurz darauf
        std::string err, stripped = text;
        stripped.erase(0, stripped.find_first_not_of(" \t\n"));
        bool ok = true, changed = true;
        if (a.num == 0) {
            if (stripped.empty()) return;
            ok = document->add_note(page, a.r.x0, a.r.y0, text, err);
        } else if (st->deleted || (stripped.empty() && a.type == PDF_ANNOT_TEXT)) {
            ok = document->delete_annot(page, a.num, err);
        } else if (text != a.text) {
            ok = document->set_annot_text(page, a.num, text, err);
        } else {
            changed = false;
        }
        if (!ok) error("Die Anmerkung konnte nicht geändert werden", err);
        if (changed) content_changed();
    });
    gtk_popover_popup(GTK_POPOVER(pop));
    gtk_widget_grab_focus(tv);
}

void Win::save_image(int page, float x, float y, bool to_clipboard) {
    RawImage img;
    if (!document || !document->image_at(page, x, y, &img) || img.w <= 0) {
        error("Das Bild konnte nicht gelesen werden", "");
        return;
    }
    int n = img.alpha ? 4 : 3;
    GBytes* bytes = g_bytes_new(img.data.data(), img.data.size());
    GdkTexture* tex = gdk_memory_texture_new(img.w, img.h, img.alpha ? GDK_MEMORY_R8G8B8A8_PREMULTIPLIED : GDK_MEMORY_R8G8B8,
                                             bytes, (gsize)img.w * n);
    g_bytes_unref(bytes);
    if (to_clipboard) {
        gdk_clipboard_set_texture(gtk_widget_get_clipboard(window), tex);
        g_object_unref(tex);
        toast(S("Bild kopiert (%d × %d)", img.w, img.h));
        return;
    }
    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_initial_name(dlg, S("seite-%d-bild.png", page + 1).c_str());
    struct Ctx { Win* w; GdkTexture* tex; };
    gtk_file_dialog_save(dlg, GTK_WINDOW(window), nullptr, [](GObject* src, GAsyncResult* res, gpointer data) {
        Ctx* c = (Ctx*)data;
        GFile* f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, nullptr);
        if (f) {
            char* raw = g_file_get_path(f);
            std::string path = raw ? raw : "";
            g_free(raw);
            if (!g_str_has_suffix(path.c_str(), ".png") && !g_str_has_suffix(path.c_str(), ".PNG")) path += ".png";
            if (!gdk_texture_save_to_png(c->tex, path.c_str())) c->w->error("Das Bild konnte nicht gespeichert werden", path);
            else c->w->toast("Bild gespeichert");
            g_object_unref(f);
        }
        g_object_unref(c->tex);
        delete c;
    }, new Ctx{this, tex});
    g_object_unref(dlg);
}

// ------------------------------------------------------------------ Oberfläche
void Win::add_action(const char* name, std::vector<const char*> accels, Fn f, GSimpleAction** out) {
    GSimpleAction* a = g_simple_action_new(name, nullptr);
    on(a, "activate", std::move(f));
    g_action_map_add_action(G_ACTION_MAP(window), G_ACTION(a));
    accels.push_back(nullptr);
    gtk_application_set_accels_for_action(app, S("win.%s", name).c_str(), accels.data());
    if (out) *out = a;
    g_object_unref(a);
}

static GtkWidget* icon_button(const char* icon, const char* action, const char* tip) {
    GtkWidget* b = gtk_button_new_from_icon_name(icon);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(b), action);
    gtk_widget_set_tooltip_text(b, tip);
    return b;
}

void Win::build_actions() {
    add_action("open", {"<Control>o"}, [this] { confirm_unsaved([this] { open_dialog(); }); });
    add_action("save", {"<Control>s"}, [this] { save(); }, &act_save);
    add_action("print", {"<Control>p"}, [this] { print(); });
    add_action("save-copy", {"<Control><Shift>s"}, [this] { save_copy(); });
    add_action("back", {"<Alt>Left"}, [this] { go_back(); });
    add_action("forward", {"<Alt>Right"}, [this] { go_forward(); });
    add_action("zoom-in", {"<Control>plus", "<Control>equal", "<Control>KP_Add"}, [this] { set_zoom(view->scale * 1.2); });
    add_action("zoom-out", {"<Control>minus", "<Control>KP_Subtract"}, [this] { set_zoom(view->scale / 1.2); });
    add_action("zoom-reset", {"<Control>0"}, [this] { set_zoom(PX_PER_PT); });
    add_action("fit-width", {}, [this] { set_fit(FIT_WIDTH); });
    add_action("fit-page", {}, [this] { set_fit(FIT_PAGE); });
    for (int pct : {50, 75, 100, 125, 150, 200, 300, 400})
        add_action(S("zoom-%d", pct).c_str(), {}, [this, pct] { set_zoom(pct / 100.0 * PX_PER_PT); });
    add_action("search", {"<Control>f"}, [this] { open_search(); });
    add_action("search-next", {"F3", "<Control>g"}, [this] { search_step(1); });
    add_action("search-prev", {"<Shift>F3", "<Control><Shift>g"}, [this] { search_step(-1); });
    add_action("copy", {"<Control>c"}, [this] {
        GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(window));
        if (typing()) gtk_widget_activate_action(focus, "clipboard.copy", nullptr);
        else copy_selection();
    }, &act_copy);
    g_simple_action_set_enabled(act_copy, FALSE);       // nur mit Auswahl, sonst bleibt Strg+C für Eingabefelder
    add_action("select-all", {"<Control>a"}, [this] {
        GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(window));
        if (typing()) gtk_widget_activate_action(focus, "selection.select-all", nullptr);
        else if (document) view->select_all();
    });
    add_action("fullscreen", {"F11"}, [this] { toggle_fullscreen(); });
    add_action("sidebar", {"F9"}, [this] { adw_overlay_split_view_set_show_sidebar(split, !adw_overlay_split_view_get_show_sidebar(split)); });
    add_action("next-page", {"<Control>Page_Down"}, [this] { if (document) go(view->step_page(1), 0, NAN, false); });
    add_action("prev-page", {"<Control>Page_Up"}, [this] { if (document) go(view->step_page(-1), 0, NAN, false); });
    add_action("goto-page", {"<Control>l"}, [this] {
        gtk_widget_grab_focus(page_entry);
        gtk_editable_select_region(GTK_EDITABLE(page_entry), 0, -1);
    });
    add_action("reload", {"<Control>r"}, [this] { reload_tries = 0; try_reload(true); });
    add_action("present", {"F5"}, [this] { start_presentation(); });
    add_action("close", {"<Control>w"}, [this] { gtk_window_close(GTK_WINDOW(window)); });
    add_action("shortcuts", {"<Control>question"}, [this] {
        AdwShortcutsDialog* d = ADW_SHORTCUTS_DIALOG(adw_shortcuts_dialog_new());
        auto section = [&](const char* title_, std::vector<std::pair<const char*, const char*>> items) {
            AdwShortcutsSection* s = adw_shortcuts_section_new(title_);
            for (auto& [t, a] : items) adw_shortcuts_section_add(s, adw_shortcuts_item_new(t, a));
            adw_shortcuts_dialog_add(d, s);
        };
        section("Dokument", {{"Öffnen", "<Control>o"}, {"Speichern", "<Control>s"}, {"Drucken", "<Control>p"}, {"Neu laden", "<Control>r"},
                             {"Speichern unter", "<Control><Shift>s"}, {"Schließen", "<Control>w"},
                             {"Seitenleiste", "F9"}, {"Seiten bearbeiten ein/aus", "F8"}, {"Vollbild", "F11"}, {"Dunkelmodus", "<Control>d"}});
        section("Bewegen", {{"Scrollen", "Up Down"}, {"Seitenweise", "space Page_Down Page_Up"},
                            {"Nächste / vorige Seite", "n p"},
                            {"Doppelseiten um eine Seite versetzen", "<Shift>n <Shift>p"}, {"Anfang / Ende", "<Control>Home <Control>End"},
                            {"Zu Seite springen", "<Control>l"}, {"Zurück / vor (nach Link)", "<Alt>Left <Alt>Right"}});
        section("Darstellung", {{"Fortlaufend ein/aus", "c"}, {"Einzel-/Doppelseiten wechseln", "d"},
                                {"Präsentation", "F5"}});
        section("In der Präsentation", {{"Weiter", "space Right"}, {"Zurück", "BackSpace Left"},
                                        {"Schwarzer Bildschirm", "b"}, {"Stoppuhr anhalten / zurücksetzen", "t r"},
                                        {"Bildschirme tauschen", "s"}, {"Beenden", "Escape"}});
        section("Ansicht", {{"Vergrößern / verkleinern", "plus minus"}, {"Vergrößern / verkleinern (auch im Suchfeld)", "<Control>plus <Control>minus"}, {"100 %", "<Control>0"},
                            {"Seitenbreite", "w"}, {"Ganze Seite", "f"}});
        section("Suche und Text", {{"Suchen", "<Control>f slash"}, {"Nächster / voriger Treffer", "Return <Shift>Return"},
                                   {"Nächster / voriger Treffer (überall)", "F3 <Shift>F3"},
                                   {"Kopieren", "<Control>c"}, {"Alles auswählen", "<Control>a"},
                                   {"Vorschau / Suche schließen", "Escape"}});
        adw_dialog_present(ADW_DIALOG(d), window);
    });
    add_action("about", {}, [this] {
        adw_show_about_dialog(window, "application-name", "Boar's View", "version", "1.0",
                              "application-icon", "de.tobimath.BoarsView",
                              "comments", "Schneller PDF-Betrachter mit verketteten Link-Vorschauen und Formelsuche. "
                                          "Rendering: MuPDF.\n\n"
                                          "Die Suche findet Text und Formeln. Formeln lassen sich in LaTeX- oder "
                                          "Typst-Schreibweise eingeben, zum Beispiel \\alpha^2, \\frac{a}{b}, "
                                          "sum_(i=1)^n oder x in RR.",
                              "developer-name", "Tobias Schnieders und Jonathan Frey",
                              "copyright", "© 2026 Tobias Schnieders und Jonathan Frey",
                              "license-type", GTK_LICENSE_AGPL_3_0, nullptr);
    });

    // Schalter mit Zustand
    auto toggle = [&](const char* name, bool initial, std::function<void(bool)> f) {
        GSimpleAction* a = g_simple_action_new_stateful(name, nullptr, g_variant_new_boolean(initial));
        auto* fp = new std::function<void(bool)>(std::move(f));
        g_signal_connect_data(a, "change-state", G_CALLBACK(+[](GSimpleAction* act, GVariant* v, gpointer d) {
            g_simple_action_set_state(act, v);
            (*(std::function<void(bool)>*)d)(g_variant_get_boolean(v));
        }), fp, [](gpointer d, GClosure*) { delete (std::function<void(bool)>*)d; }, (GConnectFlags)0);
        g_action_map_add_action(G_ACTION_MAP(window), G_ACTION(a));
        g_object_unref(a);
    };
    toggle("edit-pages", false, [this](bool v) { set_edit_mode(v); });
    const char* edit_accels[] = {"F8", nullptr};
    gtk_application_set_accels_for_action(app, "win.edit-pages", edit_accels);
    toggle("previews", previews_enabled, [this](bool v) {
        previews_enabled = v;
        if (!v) reset_previews();
    });
    toggle("highlight-links", highlight_links, [this](bool v) {
        highlight_links = v;
        redraw_all();
    });
    toggle("invert-pages", invert_pages, [this](bool v) {
        invert_pages = v;
        redraw_all();
    });
    std::string scheme = settings().str("color-scheme", "system");
    // Das gespeicherte Farbschema auch wirklich anwenden, nicht nur im Menü anzeigen
    adw_style_manager_set_color_scheme(adw_style_manager_get_default(),
                                       scheme == "dark" ? ADW_COLOR_SCHEME_FORCE_DARK
                                       : scheme == "light" ? ADW_COLOR_SCHEME_FORCE_LIGHT : ADW_COLOR_SCHEME_DEFAULT);

    // Darstellung: fortlaufend / Einzel- oder Doppelseiten
    toggle("continuous", lay_continuous, [this](bool v) {
        lay_continuous = v;
        apply_layout();
    });
    const char* lay = lay_columns == 1 ? "single" : lay_first ? "dual-cover" : "dual";
    GSimpleAction* la = g_simple_action_new_stateful("page-layout", G_VARIANT_TYPE_STRING, g_variant_new_string(lay));
    g_signal_connect(la, "change-state", G_CALLBACK(+[](GSimpleAction* act, GVariant* v, gpointer d) {
        g_simple_action_set_state(act, v);
        Win* w = (Win*)d;
        const char* s = g_variant_get_string(v, nullptr);
        w->lay_columns = g_str_equal(s, "single") ? 1 : 2;
        w->lay_first = g_str_equal(s, "dual-cover") ? 1 : 0;
        w->apply_layout();
    }), this);
    g_action_map_add_action(G_ACTION_MAP(window), G_ACTION(la));
    g_object_unref(la);
    GSimpleAction* cs = g_simple_action_new_stateful("color-scheme", G_VARIANT_TYPE_STRING, g_variant_new_string(scheme.c_str()));
    g_signal_connect(cs, "change-state", G_CALLBACK(+[](GSimpleAction* act, GVariant* v, gpointer d) {
        g_simple_action_set_state(act, v);
        const char* s = g_variant_get_string(v, nullptr);
        settings().set("color-scheme", std::string(s));
        adw_style_manager_set_color_scheme(adw_style_manager_get_default(),
                                           g_str_equal(s, "dark") ? ADW_COLOR_SCHEME_FORCE_DARK
                                           : g_str_equal(s, "light") ? ADW_COLOR_SCHEME_FORCE_LIGHT : ADW_COLOR_SCHEME_DEFAULT);
        ((Win*)d)->redraw_all();
    }), this);
    g_action_map_add_action(G_ACTION_MAP(window), G_ACTION(cs));
    g_object_unref(cs);
    const char* dark_accels[] = {"<Control>d", nullptr};
    add_action("toggle-dark", {}, [this] {
        bool dark = dark_ui();
        g_action_group_activate_action(G_ACTION_GROUP(window), "color-scheme", g_variant_new_string(dark ? "light" : "dark"));
    });
    gtk_application_set_accels_for_action(app, "win.toggle-dark", dark_accels);
}

GtkWidget* Win::build_search_bar() {
    searchbar = gtk_search_bar_new();
    search_entry = gtk_search_entry_new();
    gtk_search_entry_set_search_delay(GTK_SEARCH_ENTRY(search_entry), 70);
    gtk_widget_set_hexpand(search_entry, TRUE);
    gtk_editable_set_width_chars(GTK_EDITABLE(search_entry), 34);
    on(search_entry, "search-changed", [this] { start_search(); });
    on(search_entry, "activate", [this] { search_step(1); });
    on(search_entry, "next-match", [this] { search_step(1); });
    on(search_entry, "previous-match", [this] { search_step(-1); });
    GtkEventController* key = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(key, GTK_PHASE_CAPTURE);
    g_signal_connect(key, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint k, guint, GdkModifierType m, gpointer d) -> gboolean {
        if ((k == GDK_KEY_Return || k == GDK_KEY_KP_Enter) && (m & GDK_SHIFT_MASK)) {
            ((Win*)d)->search_step(-1);
            return TRUE;
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(search_entry, key);

    GtkWidget* prev = icon_button("go-up-symbolic", "win.search-prev", "Voriger Treffer (Umschalt+Enter)");
    GtkWidget* next = icon_button("go-down-symbolic", "win.search-next", "Nächster Treffer (Enter)");
    GtkWidget* nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(nav, "linked");
    gtk_box_append(GTK_BOX(nav), prev);
    gtk_box_append(GTK_BOX(nav), next);
    case_btn = gtk_toggle_button_new_with_label("Aa");
    gtk_widget_set_tooltip_text(case_btn, "Groß-/Kleinschreibung beachten");
    on(case_btn, "toggled", [this] { start_search(); });
    search_label = gtk_label_new("");
    gtk_widget_add_css_class(search_label, "dim-label");
    gtk_widget_add_css_class(search_label, "numeric");
    gtk_label_set_width_chars(GTK_LABEL(search_label), 15);
    gtk_label_set_xalign(GTK_LABEL(search_label), 0);

    GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    for (GtkWidget* w : {search_entry, nav, case_btn, search_label}) gtk_box_append(GTK_BOX(row), w);

    // Formelvorschau: zeigt gesetzt, wonach gesucht wird
    formula_area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(formula_area), 46);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(formula_area), 120);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(formula_area), [](GtkDrawingArea* a, cairo_t* cr, int w, int h, gpointer d) {
        Win* win = (Win*)d;
        const Query& mq = win->query.formula ? *win->query.formula : win->query;
        if (!mq.math) return;
        double natural = math_draw(cr, GTK_WIDGET(a), mq.tree, 21, w, h);
        int want = std::clamp((int)natural + 12, 120, 620);
        if (std::abs(gtk_drawing_area_get_content_width(a) - want) > 6) {
            g_object_set_data(G_OBJECT(a), "want", GINT_TO_POINTER(want));
            g_idle_add([](gpointer p) -> gboolean {
                GtkDrawingArea* da = GTK_DRAWING_AREA(p);
                gtk_drawing_area_set_content_width(da, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(da), "want")));
                g_object_unref(da);
                return G_SOURCE_REMOVE;
            }, g_object_ref(a));
        }
    }, this, nullptr);
    formula_label = gtk_label_new("");
    gtk_widget_add_css_class(formula_label, "dim-label");
    gtk_widget_add_css_class(formula_label, "caption");
    gtk_label_set_ellipsize(GTK_LABEL(formula_label), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(formula_label), 0);
    gtk_widget_set_hexpand(formula_label, TRUE);
    GtkWidget* frow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(frow, "bv-formula");
    gtk_box_append(GTK_BOX(frow), formula_area);
    gtk_box_append(GTK_BOX(frow), formula_label);
    formula_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_duration(GTK_REVEALER(formula_revealer), 120);
    gtk_revealer_set_child(GTK_REVEALER(formula_revealer), frow);

    GtkWidget* col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(col), row);
    gtk_box_append(GTK_BOX(col), formula_revealer);
    GtkWidget* clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 820);
    adw_clamp_set_child(ADW_CLAMP(clamp), col);
    gtk_search_bar_set_child(GTK_SEARCH_BAR(searchbar), clamp);
    gtk_search_bar_connect_entry(GTK_SEARCH_BAR(searchbar), GTK_EDITABLE(search_entry));
    on(searchbar, "notify::search-mode-enabled", [this] {
        update_bars();
        if (!gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(searchbar))) {
            cancel_search();
            gtk_revealer_set_reveal_child(GTK_REVEALER(formula_revealer), FALSE);
            search_ui();
            redraw_all();
            if (view) gtk_widget_grab_focus(view->widget);
        } else {
            start_search();
        }
    });
    return searchbar;
}

GtkWidget* Win::build_sidebar() {
    // Gliederung
    GtkListItemFactory* of = gtk_signal_list_item_factory_new();
    g_signal_connect(of, "setup", G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* li, gpointer) {
        GtkWidget* exp = gtk_tree_expander_new();
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget* t = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(t), 0);
        gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(t, TRUE);
        GtkWidget* p = gtk_label_new("");
        gtk_widget_add_css_class(p, "dim-label");
        gtk_widget_add_css_class(p, "numeric");
        gtk_box_append(GTK_BOX(box), t);
        gtk_box_append(GTK_BOX(box), p);
        gtk_tree_expander_set_child(GTK_TREE_EXPANDER(exp), box);
        gtk_list_item_set_child(li, exp);
    }), nullptr);
    g_signal_connect(of, "bind", G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* li, gpointer data) {
        Win* w = (Win*)data;
        GtkTreeListRow* row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(li));
        GtkWidget* exp = gtk_list_item_get_child(li);
        gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(exp), row);
        GObject* item = G_OBJECT(gtk_tree_list_row_get_item(row));
        int i = GPOINTER_TO_INT(g_object_get_data(item, "i")) - 1;
        GtkWidget* box = gtk_tree_expander_get_child(GTK_TREE_EXPANDER(exp));
        GtkWidget* t = gtk_widget_get_first_child(box);
        GtkWidget* p = gtk_widget_get_last_child(box);
        if (i >= 0 && i < (int)w->outline.size()) {
            gtk_label_set_text(GTK_LABEL(t), w->outline[i].title.c_str());
            gtk_widget_set_tooltip_text(t, w->outline[i].title.c_str());
            gtk_label_set_text(GTK_LABEL(p), w->outline[i].page >= 0 ? S("%d", w->outline[i].page + 1).c_str() : "");
        }
        g_object_unref(item);
    }), this);
    outline_view = gtk_list_view_new(nullptr, of);
    gtk_list_view_set_single_click_activate(GTK_LIST_VIEW(outline_view), TRUE);
    gtk_widget_add_css_class(outline_view, "navigation-sidebar");
    g_signal_connect(outline_view, "activate", G_CALLBACK(+[](GtkListView* lv, guint pos, gpointer data) {
        Win* w = (Win*)data;
        GtkTreeListRow* row = GTK_TREE_LIST_ROW(g_list_model_get_item(G_LIST_MODEL(gtk_list_view_get_model(lv)), pos));
        if (!row) return;
        GObject* item = G_OBJECT(gtk_tree_list_row_get_item(row));
        int i = GPOINTER_TO_INT(g_object_get_data(item, "i")) - 1;
        if (i >= 0 && i < (int)w->outline.size() && w->outline[i].page >= 0) w->go(w->outline[i].page, w->outline[i].y);
        g_object_unref(item);
        g_object_unref(row);
    }), this);
    GtkWidget* osw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(osw), outline_view);
    gtk_widget_set_vexpand(osw, TRUE);
    outline_empty = adw_status_page_new();
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(outline_empty), "view-list-symbolic");
    adw_status_page_set_title(ADW_STATUS_PAGE(outline_empty), "Keine Gliederung");
    adw_status_page_set_description(ADW_STATUS_PAGE(outline_empty), "Dieses Dokument enthält kein Inhaltsverzeichnis.");
    gtk_widget_add_css_class(outline_empty, "compact");
    gtk_widget_set_vexpand(outline_empty, TRUE);
    GtkWidget* obox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(obox), osw);
    gtk_box_append(GTK_BOX(obox), outline_empty);

    // Trefferliste mit Textausschnitt
    results_model = gtk_string_list_new(nullptr);
    results_sel = gtk_single_selection_new(G_LIST_MODEL(results_model));
    gtk_single_selection_set_autoselect(results_sel, FALSE);
    gtk_single_selection_set_can_unselect(results_sel, TRUE);
    GtkListItemFactory* rf = gtk_signal_list_item_factory_new();
    g_signal_connect(rf, "setup", G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* li, gpointer) {
        GtkWidget* l = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_label_set_wrap(GTK_LABEL(l), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_lines(GTK_LABEL(l), 2);
        gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
        gtk_label_set_use_markup(GTK_LABEL(l), TRUE);
        gtk_widget_set_margin_top(l, 3);
        gtk_widget_set_margin_bottom(l, 3);
        gtk_list_item_set_child(li, l);
    }), nullptr);
    g_signal_connect(rf, "bind", G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* li, gpointer) {
        GtkStringObject* so = GTK_STRING_OBJECT(gtk_list_item_get_item(li));
        gtk_label_set_markup(GTK_LABEL(gtk_list_item_get_child(li)), gtk_string_object_get_string(so));
    }), nullptr);
    results_view = gtk_list_view_new(GTK_SELECTION_MODEL(results_sel), rf);
    gtk_widget_add_css_class(results_view, "navigation-sidebar");
    on(results_sel, "notify::selected", [this] {
        if (results_internal) return;
        guint pos = gtk_single_selection_get_selected(results_sel);
        if (pos == GTK_INVALID_LIST_POSITION || pos >= hits.size()) return;
        cur_hit = (int)pos;
        show_match();
        search_ui();
        redraw_all();
    });
    GtkWidget* rsw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(rsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rsw), results_view);
    gtk_widget_set_vexpand(rsw, TRUE);

    side_stack = gtk_stack_new();
    gtk_stack_add_titled(GTK_STACK(side_stack), obox, "outline", "Gliederung");
    // Seiten-Miniaturen: dieselbe Ansicht wie im Hauptfenster, nur klein
    thumbs = doc_view_new(this, nullptr, 14);
    thumbs->thumbs = true;
    thumbs->fit = FIT_WIDTH;
    thumbs->scale = 0.25;
    GtkWidget* tsw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(tsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(tsw), thumbs->widget);
    gtk_widget_set_vexpand(tsw, TRUE);
    on(thumbs->widget, "map", [this] { later(0, [this] { if (thumbs) sync_thumbs(); }); });
    gtk_stack_add_titled(GTK_STACK(side_stack), tsw, "pages", "Seiten");
    gtk_stack_add_titled(GTK_STACK(side_stack), rsw, "search", "Treffer");
    GtkWidget* switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(side_stack));
    gtk_widget_set_halign(switcher, GTK_ALIGN_CENTER);
    set_margins(switcher, 6);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(box), switcher);
    gtk_box_append(GTK_BOX(box), side_stack);
    return box;
}

void Win::build() {
    window = adw_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(window), (int)settings().num("width", 1000), (int)settings().num("height", 1050));
    gtk_window_set_icon_name(GTK_WINDOW(window), "de.tobimath.BoarsView");
    previews_enabled = settings().num("previews", 1) != 0;
    invert_pages = settings().num("invert-pages", 1) != 0;
    highlight_links = settings().num("highlight-links", 1) != 0;
    lay_columns = settings().num("columns", 1) == 2 ? 2 : 1;
    lay_first = settings().num("dual-first", 0) != 0;
    lay_continuous = settings().num("continuous", 1) != 0;
    build_actions();

    GtkWidget* header = adw_header_bar_new();
    title = ADW_WINDOW_TITLE(adw_window_title_new("Boar's View", ""));
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), GTK_WIDGET(title));
    GtkWidget* side_btn = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(side_btn), "sidebar-show-symbolic");
    gtk_widget_set_tooltip_text(side_btn, "Seitenleiste (F9)");
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), side_btn);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), icon_button("document-open-symbolic", "win.open", "Öffnen (Strg+O)"));
    page_entry = gtk_entry_new();
    gtk_editable_set_width_chars(GTK_EDITABLE(page_entry), 4);
    gtk_editable_set_max_width_chars(GTK_EDITABLE(page_entry), 5);
    gtk_entry_set_alignment(GTK_ENTRY(page_entry), 1);
    gtk_entry_set_input_purpose(GTK_ENTRY(page_entry), GTK_INPUT_PURPOSE_DIGITS);
    gtk_widget_set_tooltip_text(page_entry, "Seite (Strg+L)");
    on(page_entry, "activate", [this] {
        int p = atoi(gtk_editable_get_text(GTK_EDITABLE(page_entry)));
        if (document && p >= 1) go(p - 1, 0);
        shown_page = -1;
        update_page_ui();
        gtk_widget_grab_focus(view->widget);
    });
    page_total = gtk_label_new("");
    gtk_widget_add_css_class(page_total, "dim-label");
    gtk_widget_add_css_class(page_total, "numeric");
    GtkWidget* pbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(pbox), page_entry);
    gtk_box_append(GTK_BOX(pbox), page_total);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), pbox);

    // Hauptmenü
    GMenu* menu = g_menu_new();
    GMenu* s1 = g_menu_new();
    g_menu_append(s1, "Öffnen …", "win.open");
    g_menu_append(s1, "Speichern", "win.save");
    g_menu_append(s1, "Kopie speichern …", "win.save-copy");
    g_menu_append(s1, "Drucken …", "win.print");
    g_menu_append(s1, "Neu laden", "win.reload");
    g_menu_append(s1, "Seiten bearbeiten", "win.edit-pages");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(s1));
    GMenu* s2 = g_menu_new();
    g_menu_append(s2, "Link-Vorschau beim Überfahren", "win.previews");
    g_menu_append(s2, "Links hervorheben", "win.highlight-links");
    g_menu_append(s2, "Vollbild", "win.fullscreen");
    GMenu* sl = g_menu_new();
    g_menu_append(sl, "Fortlaufend", "win.continuous");
    g_menu_append(sl, "Einzelne Seiten", "win.page-layout::single");
    g_menu_append(sl, "Zwei Seiten (1–2, 3–4, …)", "win.page-layout::dual");
    g_menu_append(sl, "Zwei Seiten (1, 2–3, 4–5, …)", "win.page-layout::dual-cover");
    g_menu_append_section(menu, "Darstellung", G_MENU_MODEL(sl));
    GMenu* sp = g_menu_new();
    g_menu_append(sp, "Präsentation", "win.present");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(sp));
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(s2));
    GMenu* s3 = g_menu_new();
    g_menu_append(s3, "Wie das System", "win.color-scheme::system");
    g_menu_append(s3, "Hell", "win.color-scheme::light");
    g_menu_append(s3, "Dunkel", "win.color-scheme::dark");
    g_menu_append(s3, "Seiten im Dunkelmodus abdunkeln", "win.invert-pages");
    g_menu_append_section(menu, "Erscheinungsbild", G_MENU_MODEL(s3));
    GMenu* s4 = g_menu_new();
    g_menu_append(s4, "Tastenkürzel", "win.shortcuts");
    g_menu_append(s4, "Info zu Boar's View", "win.about");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(s4));
    GtkWidget* menu_btn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_btn), "open-menu-symbolic");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_btn), G_MENU_MODEL(menu));
    gtk_menu_button_set_primary(GTK_MENU_BUTTON(menu_btn), TRUE);
    gtk_widget_set_tooltip_text(menu_btn, "Hauptmenü (F10)");
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), menu_btn);

    GtkWidget* search_btn = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(search_btn), "edit-find-symbolic");
    gtk_widget_set_tooltip_text(search_btn, "Suchen (Strg+F)");
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), search_btn);

    GMenu* zm = g_menu_new();
    GMenu* z1 = g_menu_new();
    g_menu_append(z1, "Seitenbreite", "win.fit-width");
    g_menu_append(z1, "Ganze Seite", "win.fit-page");
    g_menu_append_section(zm, nullptr, G_MENU_MODEL(z1));
    GMenu* z2 = g_menu_new();
    for (int pct : {50, 75, 100, 125, 150, 200, 300, 400}) g_menu_append(z2, S("%d %%", pct).c_str(), S("win.zoom-%d", pct).c_str());
    g_menu_append_section(zm, nullptr, G_MENU_MODEL(z2));
    zoom_button = gtk_menu_button_new();
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(zoom_button), G_MENU_MODEL(zm));
    gtk_menu_button_set_label(GTK_MENU_BUTTON(zoom_button), "100 %");
    gtk_widget_set_tooltip_text(zoom_button, "Zoom (Strg+Mausrad)");
    gtk_widget_add_css_class(zoom_button, "numeric");
    GtkWidget* zbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_append(GTK_BOX(zbox), icon_button("zoom-out-symbolic", "win.zoom-out", "Verkleinern (Strg+-)"));
    gtk_box_append(GTK_BOX(zbox), zoom_button);
    gtk_box_append(GTK_BOX(zbox), icon_button("zoom-in-symbolic", "win.zoom-in", "Vergrößern (Strg++)"));
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), zbox);

    // Inhalt
    view = doc_view_new(this, nullptr, PAGE_GAP);
    view->scale = std::clamp(settings().num("zoom", PX_PER_PT), 0.2, 10.0);
    view->fit = (int)settings().num("fit", FIT_NONE);
    view->columns = lay_columns;
    view->dual_first = lay_first;
    view->continuous = lay_continuous;
    scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), view->widget);
    overlay = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(overlay), scroller);
    status_page = adw_status_page_new();
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(status_page), "x-office-document-symbolic");
    adw_status_page_set_title(ADW_STATUS_PAGE(status_page), "Kein Dokument geöffnet");
    adw_status_page_set_description(ADW_STATUS_PAGE(status_page), "Öffne eine PDF-Datei oder ziehe sie in dieses Fenster.");
    GtkWidget* open_btn = gtk_button_new_with_label("Öffnen …");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(open_btn), "win.open");
    gtk_widget_add_css_class(open_btn, "pill");
    gtk_widget_add_css_class(open_btn, "suggested-action");
    gtk_widget_set_halign(open_btn, GTK_ALIGN_CENTER);
    adw_status_page_set_child(ADW_STATUS_PAGE(status_page), open_btn);
    content_stack = gtk_stack_new();
    gtk_stack_add_named(GTK_STACK(content_stack), status_page, "empty");
    gtk_stack_add_named(GTK_STACK(content_stack), overlay, "doc");
    toasts = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
    adw_toast_overlay_set_child(toasts, content_stack);

    split = ADW_OVERLAY_SPLIT_VIEW(adw_overlay_split_view_new());
    adw_overlay_split_view_set_sidebar(split, build_sidebar());
    adw_overlay_split_view_set_content(split, GTK_WIDGET(toasts));
    adw_overlay_split_view_set_show_sidebar(split, settings().num("sidebar", 0) != 0);
    adw_overlay_split_view_set_max_sidebar_width(split, 340);
    g_object_bind_property(side_btn, "active", split, "show-sidebar", (GBindingFlags)(G_BINDING_BIDIRECTIONAL | G_BINDING_SYNC_CREATE));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(side_btn), settings().num("sidebar", 0) != 0);

    toolbar = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    adw_toolbar_view_add_top_bar(toolbar, header);
    adw_toolbar_view_add_top_bar(toolbar, build_search_bar());
    adw_toolbar_view_add_top_bar(toolbar, build_edit_bar());
    adw_toolbar_view_set_content(toolbar, GTK_WIDGET(split));
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), GTK_WIDGET(toolbar));
    g_object_bind_property(search_btn, "active", searchbar, "search-mode-enabled", G_BINDING_BIDIRECTIONAL);

    static bool css_loaded = false;     // gilt für die ganze Anwendung, nicht je Fenster
    if (!css_loaded) {
        css_loaded = true;
        GtkCssProvider* css = gtk_css_provider_new();
        gtk_css_provider_load_from_string(css,
            ".bv-preview { background-color: var(--popover-bg-color); color: var(--popover-fg-color);"
            "  border-radius: 12px; padding: 6px 6px 6px 6px;"
            "  box-shadow: 0 3px 16px rgba(0,0,0,0.38), 0 0 0 1px rgba(0,0,0,0.14); }"
            ".bv-preview > label { margin: 0 4px; }"
            ".bv-preview-scroll { border-radius: 7px; border: 1px solid alpha(currentColor, 0.18); }"
            ".bv-menu button { padding: 3px 10px; min-height: 28px; font-weight: normal; border-radius: 6px; }"
            ".bv-menu separator { margin: 4px 0; }"
            ".bv-formula { padding: 0 4px 2px 4px; }"
            "window.bv-present { background: black; }"
            "window.bv-console { background: #1e1e1e; color: #f0f0f0; }"
            ".bv-console .bv-timer { font-size: 84px; font-weight: 300; font-feature-settings: 'tnum'; }"
            ".bv-console .bv-clock { font-size: 44px; font-weight: 300; font-feature-settings: 'tnum'; opacity: 0.8; }"
            ".bv-console .bv-slideno { font-size: 22px; font-feature-settings: 'tnum'; }"
            ".bv-console .bv-caption { font-size: 13px; opacity: 0.6; }");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(css);
    }

    // Tasten, die keine Aktion sind
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint k, guint, GdkModifierType m, gpointer d) -> gboolean {
        return ((Win*)d)->on_key(k, m);
    }), this);
    gtk_widget_add_controller(window, keys);

    // Dateien hineinziehen
    GtkDropTarget* drop = gtk_drop_target_new(G_TYPE_FILE, GDK_ACTION_COPY);
    g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget*, const GValue* value, double, double, gpointer d) -> gboolean {
        Win* w = (Win*)d;
        GFile* f = G_FILE(g_value_get_object(value));
        char* path = f ? g_file_get_path(f) : nullptr;
        if (!path) return FALSE;
        std::string p = path;
        g_free(path);
        w->soon(0, [w, p] { w->confirm_unsaved([w, p] { w->load(p); }); });
        return TRUE;
    }), this);
    gtk_widget_add_controller(window, GTK_EVENT_CONTROLLER(drop));

    dark_handler = on(adw_style_manager_get_default(), "notify::dark", [this] { redraw_all(); });
    // In einem anderen Fenster umgestellt: die Auswahl im Menü dieses Fensters nachziehen
    scheme_handler = on(adw_style_manager_get_default(), "notify::color-scheme", [this] {
        AdwColorScheme cs = adw_style_manager_get_color_scheme(adw_style_manager_get_default());
        const char* s = cs == ADW_COLOR_SCHEME_FORCE_DARK ? "dark" : cs == ADW_COLOR_SCHEME_FORCE_LIGHT ? "light" : "system";
        GAction* act = g_action_map_lookup_action(G_ACTION_MAP(window), "color-scheme");
        if (act) g_simple_action_set_state(G_SIMPLE_ACTION(act), g_variant_new_string(s));
    });
    g_signal_connect(window, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer d) -> gboolean {
        Win* w = (Win*)d;
        if (w->document && w->document->dirty && !w->closing) {
            if (w->close_asked) return TRUE;        // die Frage steht schon / es wird noch gespeichert
            w->close_asked = true;
            w->confirm_unsaved([w] {
                w->closing = true;
                gtk_window_close(GTK_WINDOW(w->window));
            });
            return TRUE;        // Schließen vorerst verhindern
        }
        w->cleanup();
        return FALSE;
    }), this);
    g_signal_connect(window, "notify::fullscreened", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer d) {
        Win* w = (Win*)d;
        w->fullscreen = gtk_window_is_fullscreen(GTK_WINDOW(w->window));
        w->update_bars();
    }), this);
    update_title();
    update_zoom_ui();
}

void Win::cleanup() {
    if (!view) return;
    drop_staged();
    stop_presentation();
    remember_position();
    Settings& s = settings();
    s.set("zoom", view->scale);
    s.set("fit", view->fit);
    s.set("previews", previews_enabled ? 1 : 0);
    s.set("invert-pages", invert_pages ? 1 : 0);
    s.set("highlight-links", highlight_links ? 1 : 0);
    s.set("columns", lay_columns);
    s.set("dual-first", lay_first);
    s.set("continuous", lay_continuous ? 1 : 0);
    s.set("sidebar", adw_overlay_split_view_get_show_sidebar(split) ? 1 : 0);
    if (!fullscreen && !gtk_window_is_maximized(GTK_WINDOW(window))) {
        s.set("width", gtk_widget_get_width(window));
        s.set("height", gtk_widget_get_height(window));
    }
    s.save();
    for (auto& p : print_temps) g_remove(p.c_str());
    *alive = false;
    cancel_search();
    reset_previews();
    cancel(reload_timer);
    cancel(poll_timer);
    cancel(search_ui_timer);
    if (monitor) {
        g_file_monitor_cancel(monitor);
        g_clear_object(&monitor);
    }
    if (rend) rend->shutdown();
    view->detach();
    view = nullptr;
    thumbs->detach();
    thumbs = nullptr;
    if (dark_handler) g_signal_handler_disconnect(adw_style_manager_get_default(), dark_handler);
    if (scheme_handler) g_signal_handler_disconnect(adw_style_manager_get_default(), scheme_handler);
    dark_handler = scheme_handler = 0;
}

// ------------------------------------------------------------------ Selbsttest (Entwicklung)
// Nur mit -DBOARSVIEW_TESTING=ON eingebaut.
#ifdef BOARSVIEW_TESTING
// BOARSVIEW_TEST="befehl;befehl;…" spielt Befehle im Abstand von 400 ms ab, z. B.
//   search=\alpha;shot=/tmp/a.png;hover=300,400;dark;zoom=150;goto=12;quit
static void save_shot(GtkWidget* window, const std::string& file) {
    GdkPaintable* p = gtk_widget_paintable_new(window);
    int w = gtk_widget_get_width(window), h = gtk_widget_get_height(window);
    GtkSnapshot* s = gtk_snapshot_new();
    gdk_paintable_snapshot(p, s, w, h);
    GskRenderNode* node = gtk_snapshot_free_to_node(s);
    if (node) {
        GskRenderer* r = gtk_native_get_renderer(GTK_NATIVE(window));
        graphene_rect_t b = GRAPHENE_RECT_INIT(0, 0, (float)w, (float)h);
        GdkTexture* t = gsk_renderer_render_texture(r, node, &b);
        gdk_texture_save_to_png(t, file.c_str());
        g_object_unref(t);
        gsk_render_node_unref(node);
    }
    g_object_unref(p);
}

void Win::run_test() {
    if (test_cmds.empty()) return;
    std::string cmd = test_cmds.front();
    test_cmds.erase(test_cmds.begin());
    std::string arg;
    size_t eq = cmd.find('=');
    if (eq != std::string::npos) {
        arg = cmd.substr(eq + 1);
        cmd.resize(eq);
    }
    double a = 0, b = 0;
    sscanf(arg.c_str(), "%lf,%lf", &a, &b);
    if (cmd == "shot") save_shot(window, arg);
    else if (cmd == "popshot") {
        for (GtkWidget* c = gtk_widget_get_first_child(view->widget); c; c = gtk_widget_get_next_sibling(c))
            if (GTK_IS_POPOVER(c) && gtk_widget_get_mapped(c)) save_shot(c, arg);
    }
    else if (cmd == "search") { open_search(); gtk_editable_set_text(GTK_EDITABLE(search_entry), arg.c_str()); }
    else if (cmd == "next") search_step(1);
    else if (cmd == "zoom") set_zoom(a / 100 * PX_PER_PT);
    else if (cmd == "fit") set_fit((int)a);
    else if (cmd == "goto") go((int)a - 1, b);
    else if (cmd == "scroll") view->scroll_by(0, a);
    else if (cmd == "scroll2" && !stack.empty()) stack.back()->view->scroll_by(0, a);
    else if (cmd == "dark") g_action_group_activate_action(G_ACTION_GROUP(window), "toggle-dark", nullptr);
    else if (cmd == "sidebar") adw_overlay_split_view_set_show_sidebar(split, TRUE);
    else if (cmd == "results") gtk_stack_set_visible_child_name(GTK_STACK(side_stack), "search");
    else if (cmd == "pages") gtk_stack_set_visible_child_name(GTK_STACK(side_stack), "pages");
    else if (cmd == "layout") g_action_group_activate_action(G_ACTION_GROUP(window), "page-layout", g_variant_new_string(arg.c_str()));
    else if (cmd == "continuous") g_action_group_activate_action(G_ACTION_GROUP(window), "continuous", nullptr);
    else if (cmd == "present") start_presentation(a != 0);
    else if (cmd == "edit") g_action_group_change_action_state(G_ACTION_GROUP(window), "edit-pages", g_variant_new_boolean(a != 0));
    else if (cmd == "psel") {       // psel=3,5: Seiten 3 bis 5 auswählen
        page_sel.clear();
        for (int p = (int)a; p <= (int)std::max(a, b); p++) page_sel.insert(p - 1);
        edit_ui();
        thumbs->queue_draw();
    }
    else if (cmd == "prot") rotate_pages((int)a);
    else if (cmd == "pdel") delete_pages();
    else if (cmd == "pmove") move_pages((int)a);
    else if (cmd == "pdrop") thumbs_dropped((int)a - 1);
    else if (cmd == "pins") insert_files({arg});
    else if (cmd == "pexport") export_to(arg);
    else if (cmd == "pundo") undo_pages();
    else if (cmd == "key") {        // key=N: Taste mit Umschalt (Großbuchstabe) oder ohne
        guint kv = gdk_unicode_to_keyval((gunichar)arg[0]);
        on_key(kv, g_ascii_isupper(arg[0]) ? GDK_SHIFT_MASK : (GdkModifierType)0);
    }
    else if (cmd == "pkey") present_key((guint)gdk_keyval_from_name(arg.c_str()), (GdkModifierType)0);
    else if (cmd == "pshot" && pres.on) save_shot(arg.find("console") != std::string::npos && pres.console ? pres.console : pres.slide_win, arg);
    else if (cmd == "pstop") stop_presentation();
    else if (cmd == "thumb") {
        int page;
        float px, py;
        if (thumbs->locate(a, b, page, px, py, false)) thumb_clicked(page, (GdkModifierType)0, false);
    }
    else if (cmd == "hover") view->update_hover(a, b, true);
    else if (cmd == "hover2" && !stack.empty()) stack.back()->view->update_hover(a, b, true);
    else if (cmd == "links") {
        // Links der sichtbaren Seite mit Widget-Koordinaten ausgeben
        DocView* v = arg == "2" && !stack.empty() ? stack.back()->view : view;
        int page;
        float px, py;
        if (v->locate(v->view_w() / 2, v->view_h() / 2, page, px, py, true))
            if (auto pd = document->page(page)) {
                Size sz = document->size(page);
                double vy = gtk_adjustment_get_value(v->vadj);
                for (auto& l : pd->links)
                    printf("link S.%d (%.0f,%.0f) -> S.%d y=%.0f %s\n", page + 1,
                           v->page_x(page) + (l.r.x0 + l.r.x1) / 2 * v->lw[page] / sz.w,
                           v->tops[page] - vy + (l.r.y0 + l.r.y1) / 2 * v->lh[page] / sz.h, l.page + 1, l.y,
                           l.external ? l.uri.c_str() : "");
                fflush(stdout);
            }
    }
    else if (cmd == "select") { view->select_all(); }
    else if (cmd == "selword") {
        view->press_count = 1;
        view->sel_anchor = view->caret_at(a, b);
        view->sel_head = view->caret_at(a + 260, b + 40);
        view->sel_changed();
        printf("auswahl: %s\n", view->selection_text().c_str());
        fflush(stdout);
    }
    else if (cmd == "highlight") highlight_selection(view, PDF_ANNOT_HIGHLIGHT, HIGHLIGHT_COLORS[0].rgb);
    else if (cmd == "note") {
        int page;
        float px, py;
        std::string err;
        if (view->locate(a, b, page, px, py, true)) document->add_note(page, px, py, "Testnotiz", err);
        content_changed();
    }
    else if (cmd == "menu") context_menu(view, a, b);
    else if (cmd == "image") {
        int page;
        float px, py;
        RawImage img;
        if (view->locate(a, b, page, px, py, true) && document->image_at(page, px, py, &img))
            printf("bild %d x %d, alpha=%d, %zu bytes\n", img.w, img.h, (int)img.alpha, img.data.size());
        else
            printf("kein bild\n");
        fflush(stdout);
    }
    else if (cmd == "save") save();
    else if (cmd == "saveas") {
        std::string err;
        bool ok = document->save(arg, err);
        printf("saveas: %s %s\n", ok ? "ok" : "Fehler", err.c_str());
    }
    else if (cmd == "sh") { if (system(arg.c_str())) {} }
    else if (cmd == "open") load(arg);
    else if (cmd == "close") gtk_window_close(GTK_WINDOW(window));
    else if (cmd == "print") print();
    else if (cmd == "fullscreen") toggle_fullscreen();
    else if (cmd == "stats") {
        printf("treffer=%zu aktuell=%d vorschauen=%zu seite=%d zoom=%.3f suche=[%s] auswahl=[%s]\n", hits.size(), cur_hit,
               stack.size(), view->current_page() + 1, view->scale, gtk_editable_get_text(GTK_EDITABLE(search_entry)),
               view->selection_text().c_str());
        printf("seiten=%d layout=%d/%d erste=%.0fx%.0f dirty=%d undo=%zu sel=%zu\n", document ? document->n : 0, lay_columns, lay_first,
               document ? document->size(0).w : 0, document ? document->size(0).h : 0, document ? (int)document->dirty : 0,
               undo_docs.size(), page_sel.size());
        fflush(stdout);
    }
    else if (cmd == "quit") { gtk_window_close(GTK_WINDOW(window)); return; }
    soon(cmd == "wait" ? (guint)a : 400, [this] { run_test(); });
}

#endif  // BOARSVIEW_TESTING

// ------------------------------------------------------------------ Einstieg
// Reste früherer Läufe im Cache-Ordner (Druckvorlagen, Sicherungskopien nach einem Fehler), die
// älter als eine Woche sind
static void sweep_cache() {
    std::string dir = std::string(g_get_user_cache_dir()) + "/boars-view";
    GDir* d = g_dir_open(dir.c_str(), 0, nullptr);
    if (!d) return;
    gint64 limit = g_get_real_time() / G_USEC_PER_SEC - 7 * 24 * 3600;
    while (const char* name = g_dir_read_name(d)) {
        if (!g_str_has_prefix(name, "druck-") && !g_str_has_prefix(name, "speichern-")) continue;
        std::string file = dir + "/" + name;
        GStatBuf st;
        if (g_stat(file.c_str(), &st) == 0 && st.st_mtime < limit) g_remove(file.c_str());
    }
    g_dir_close(d);
}

void open_window(GtkApplication* app, const char* path) {
    static bool swept = false;
    if (!swept) sweep_cache();
    swept = true;
    Win* w = new Win;
    w->app = app;
    w->build();
    g_object_set_data_full(G_OBJECT(w->window), "boarsview-win", w, [](gpointer d) {
        Win* win = (Win*)d;
        win->cleanup();
        delete win;
    });
    gtk_window_present(GTK_WINDOW(w->window));
    std::string p = path ? path : "";
#ifdef BOARSVIEW_TESTING
    if (const char* t = g_getenv("BOARSVIEW_TEST")) {
        char** parts = g_strsplit(t, ";", -1);
        for (char** c = parts; *c; c++) w->test_cmds.push_back(*c);
        g_strfreev(parts);
    }
#endif
    // Fenster erst zeigen, dann laden
    w->soon(0, [w, p] {
        if (!p.empty()) w->load(p);
#ifdef BOARSVIEW_TESTING
        if (!w->test_cmds.empty()) w->soon(700, [w] { w->run_test(); });
#endif
    });
}

}  // namespace boarsview
