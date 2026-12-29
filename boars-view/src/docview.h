// Seitenansicht: ein einziges Widget zeichnet alle Seiten untereinander (virtuelles Scrollen über
// GtkScrollable), egal wie viele Seiten das Dokument hat. Wird im Hauptfenster und in jeder
// Link-Vorschau verwendet.
#pragma once
#include "render.h"
#include "textindex.h"

#include <unordered_map>

namespace boarsview {

struct SearchRect {
    int hit;
    Rect r;
};

struct DocView;

// Was die Ansicht von ihrem Fenster braucht.
class ViewHost {
public:
    virtual ~ViewHost() {}
    virtual Document* doc() = 0;
    virtual Renderer* renderer() = 0;
    virtual SearchIndex* index() = 0;
    virtual bool dark_pages() = 0;
    virtual bool dark_ui() = 0;
    virtual const std::vector<SearchRect>* search_rects(int page) = 0;
    virtual int current_hit() = 0;
    virtual void link_enter(DocView* v, int page, int idx, double x, double y) = 0;
    virtual void link_leave(DocView* v, int page, int idx) = 0;
    virtual void activate_link(DocView* v, const Link& link) = 0;
    virtual void annot_clicked(DocView* v, int page, const Annot& annot) = 0;
    virtual void context_menu(DocView* v, double x, double y) = 0;
    virtual void selection_started(DocView* v) = 0;
    virtual void selection_changed(DocView* v) = 0;
    virtual void view_scrolled(DocView* v) = 0;
    virtual void zoom_by(DocView* v, double factor, double x, double y) = 0;
    virtual void hold(bool on) = 0;         // während des Ziehens bleiben Vorschauen offen
    virtual bool show_links() { return true; }   // Links dezent hervorheben
    // Miniaturleiste: Taste gedrückt (release == false) bzw. ohne Ziehen wieder losgelassen
    virtual void thumb_clicked(int page, GdkModifierType mods, bool release) {}
    virtual void thumbs_dropped(int before) {}      // ausgewählte Seiten vor diese Seite gezogen
    virtual bool page_selected(int page) { return false; }
    virtual void present_click(DocView* v, int dir) {}   // Klick in der Präsentation: weiter/zurück  // Klick in der Miniatur-Leiste
};

enum { FIT_NONE = 0, FIT_WIDTH = 1, FIT_PAGE = 2 };

struct SelPos {
    int page = -1;
    uint32_t caret = 0;
    bool operator==(const SelPos& o) const { return page == o.page && caret == o.caret; }
    bool operator<(const SelPos& o) const { return page != o.page ? page < o.page : caret < o.caret; }
};

struct DocView {
    GtkWidget* widget = nullptr;
    ViewHost* host = nullptr;
    void* owner = nullptr;                  // Vorschau, zu der die Ansicht gehört (nullptr: Hauptfenster)
    double pad = 10;
    double scale = 1.3333;                  // logische Pixel je pt
    int fit = FIT_NONE;
    // Darstellung: eine oder zwei Seiten nebeneinander; fortlaufend oder nur die aktuelle Seite
    // (bzw. Doppelseite). dual_first = 1: die erste Seite steht allein (1, 2–3, 4–5, …).
    int columns = 1;
    int dual_first = 0;
    bool continuous = true;
    int base = 0;                           // nicht fortlaufend: eine Seite der gezeigten Zeile
    bool present = false;                   // Präsentation: schwarzer Grund, Klick blättert
    std::vector<double> xc;                 // linker Seitenrand relativ zur Mitte des Inhalts
    bool cursor_hidden = false;
    guint cursor_timer = 0;
    gint64 last_flip = 0;
    double wheel_acc = 0;
    bool thumbs = false;                    // Miniatur-Leiste: nur anzeigen und anklicken
    int mark_page = -1;                     // dort hervorgehobene (aktuelle) Seite
    bool edit_mode = false;                 // Miniaturen: Seiten auswählen und durch Ziehen umordnen
    int thumb_press = -1;                   // gedrückte Miniatur
    int drop_at = -1;                       // beim Ziehen: Einfügestelle (vor dieser Seite)
    GdkModifierType thumb_mods = (GdkModifierType)0;

    // Layout (logische Pixel)
    double sf = 1;                          // Gerätepixel je logischem Pixel
    int zq = 1333;                          // Gerätepixel je pt * 1000
    std::vector<double> tops, lw, lh;
    double content_w = 0, total_h = 0;
    double h_center = 0;                    // waagerechter Scrollstand, bei dem die Seiten mittig stehen
    GtkAdjustment* hadj = nullptr;
    GtkAdjustment* vadj = nullptr;
    int hpol = 0, vpol = 0;

    // Zustand
    SelPos sel_anchor, sel_head;
    std::unordered_map<int, std::vector<Rect>> sel_cache;
    std::unordered_map<int, std::shared_ptr<PageData>> held;       // Seitendaten des zuletzt gezeichneten Bilds
    std::shared_ptr<PageData> page_data(int i);
    int hover_page = -1, hover_link = -1;
    bool pointer_inside = false;
    double last_x = 0, last_y = 0;
    bool has_marker = false;
    int marker_page = 0;
    float marker_x = NAN, marker_y = 0;
    struct { bool valid = false; int page = 0; double y_pt = 0, x_pt = NAN, margin = 0; } pending;
    bool dragging = false, drag_moved = false;
    int press_count = 1;
    gint64 press_time = 0;                  // letzter Tastendruck, für Doppel-/Dreifachklick
    double press_x = 0, press_y = 0;
    double drag_x0 = 0, drag_y0 = 0;
    SelPos word_a, word_b;                  // bei Doppel-/Dreifachklick: der zuerst gewählte Bereich
    guint autoscroll = 0;
    guint relayout_idle = 0;
    guint settle_timer = 0;                 // während einer Zoomgeste: Kacheln erst anfordern, wenn sie ruht
    gint64 zoom_time = 0;
    bool zoom_burst = false;
    double laid_h = -1;                     // Ansichtshöhe beim letzten Layout
    const char* cursor_name = nullptr;
    int prio_first = -1, prio_last = -1;    // zuletzt dem Index gemeldeter Seitenbereich
    std::unordered_map<int, PangoLayout*> num_layouts;      // Miniaturen: Seitenzahlen
    void clear_num_layouts();
    std::string tooltip;
    double pinch_start = 1;

    // Aufbau
    // neues Dokument: Layout neu, Auswahl verwerfen. keep_scroll: dieselbe Datei neu geladen, die
    // Rollposition bleibt, wo sie war
    void document_changed(bool keep_scroll = false);
    std::vector<TileKey> visible_keys;      // die Kacheln des zuletzt gezeichneten Bilds
    void refresh();                         // Inhalt geändert (Anmerkung): neu zeichnen
    void layout();
    void configure();
    void set_scale(double s, double ax, double ay);     // Punkt unter (ax, ay) bleibt stehen
    void set_fit(int mode);
    void set_layout(int columns, int dual_first, bool continuous);
    int row_first(int page) const;          // erste/letzte Seite der Zeile, in der page steht
    int row_last(int page) const;
    int step_page(int dir) const;           // erste Seite der nächsten/vorigen Zeile
    bool flip(int dir);                     // nicht fortlaufend: eine Zeile weiter/zurück
    void apply_fit();
    void queue_draw() { if (widget) gtk_widget_queue_draw(widget); }

    // Lage
    int page_at(double content_y) const;
    double page_x(int i) const;             // linker Rand der Seite in Widget-Koordinaten
    bool locate(double x, double y, int& page, float& px, float& py, bool clamp) const;
    void position(int& page, double& y_pt) const;       // oberer Rand der Ansicht
    int current_page() const;               // Seite, die den größten Teil der Ansicht einnimmt
    void scroll_to(int page, double y_pt, double x_pt = NAN, double margin = 0);
    void scroll_by(double dx, double dy);
    double view_w() const { return widget ? gtk_widget_get_width(widget) : 0; }
    double view_h() const { return widget ? gtk_widget_get_height(widget) : 0; }

    // Auswahl
    bool has_selection() const { return sel_anchor.page >= 0 && sel_head.page >= 0 && !(sel_anchor == sel_head); }
    void clear_selection();
    void select_all();
    std::string selection_text();
    const std::vector<Rect>& selection_rects(int page);
    void selection_bounds(SelPos& a, SelPos& b) const;
    SelPos caret_at(double x, double y);
    void sel_changed();

    // Intern
    void snapshot(GtkSnapshot* s);
    void update_hover(double x, double y, bool inside);
    void detach();                          // Fenster verschwindet: keine Rückrufe mehr
};

DocView* doc_view_new(ViewHost* host, void* owner, double pad);

}  // namespace boarsview
