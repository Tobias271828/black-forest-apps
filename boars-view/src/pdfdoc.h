// MuPDF-Schicht: Dokument öffnen, Seiten als Anzeigelisten, Kacheln rendern, Anmerkungen, Speichern.
//
// Threads: Jeder Thread benutzt seinen eigenen (geklonten) fz_context, siehe ctx(). Das fz_document
// selbst wird nur unter Document::mu_ angefasst. Gerendert wird aus Anzeigelisten (fz_display_list),
// die unabhängig vom Dokument sind und deshalb parallel in mehreren Threads laufen dürfen.
#pragma once
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace boarsview {

struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool contains(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
    float w() const { return x1 - x0; }
    float h() const { return y1 - y0; }
    void join(const Rect& o) {
        x0 = std::min(x0, o.x0); y0 = std::min(y0, o.y0);
        x1 = std::max(x1, o.x1); y1 = std::max(y1, o.y1);
    }
};

struct Size { float w = 612, h = 792; };

fz_context* ctx();   // fz_context des aufrufenden Threads
// Gibt dem aufrufenden Thread einen ganz eigenen Kontext (eigener Speicher, keine gemeinsamen
// Sperren). Nur für Threads, die keine MuPDF-Objekte mit anderen teilen – der Suchindex.
void use_private_context();

struct Link {
    Rect r;
    std::string uri;
    bool external = false;
    int page = -1;                  // Zielseite (intern), -1: unbekannt
    float x = NAN, y = NAN;         // Ziel in pt auf der Zielseite (NAN: nicht angegeben)
};

struct Annot {
    int num = 0;                    // PDF-Objektnummer (Kennung)
    int type = 0;                   // enum pdf_annot_type
    Rect r;
    std::vector<Rect> quads;        // bei Textmarkierungen
    std::string text;               // /Contents
    bool markup() const;            // Highlight, Underline, Squiggly, StrikeOut
};

// Alles, was die Oberfläche von einer Seite braucht. Unveränderlich, wird zwischen Threads geteilt.
struct PageData {
    fz_display_list* list = nullptr;
    Rect bounds;
    std::vector<Link> links;
    std::vector<Annot> annots;
    std::string label;
    uint32_t ver = 0;
    ~PageData();
    const Link* link_at(float x, float y) const;
    const Annot* annot_at(float x, float y) const;
};

struct OutlineItem {
    std::string title;
    int page = -1;
    float y = 0;
    int depth = 0;
};

struct RawImage {
    int w = 0, h = 0;
    bool alpha = false;             // false: RGB (3 Byte), true: RGBA vormultipliziert (4 Byte)
    std::vector<unsigned char> data;
    Rect r;
};

// Eine Änderung an den Seiten des Dokuments (drehen, löschen, umordnen, einfügen).
struct PageOp {
    enum Kind { Rotate, Arrange, Insert } kind = Rotate;
    std::vector<int> pages;         // Rotate: die Seiten; Arrange: die neue Reihenfolge (bisherige Nummern)
    int degrees = 0;                // Rotate: im Uhrzeigersinn
    int at = 0;                     // Insert: vor dieser Seite (n: ans Ende)
    std::vector<std::string> files; // Insert: PDF- und Bilddateien
};

class Document {
public:
    // Öffnet die Datei. need_pw: Passwort fehlt oder ist falsch.
    static std::shared_ptr<Document> open(const std::string& path, const std::string& password,
                                          std::string& err, bool& need_pw);
    ~Document();

    int n = 0;
    std::vector<Size> sizes;
    std::string path, password, title;
    bool is_pdf = false;
    std::atomic<bool> dirty{false};     // wird beim Speichern im Hintergrund-Thread zurückgesetzt

    Size size(int i) const { return sizes[i]; }
    uint32_t version(int i);
    std::shared_ptr<PageData> page(int i);      // blockiert, bis die Seite gelesen ist
    std::shared_ptr<PageData> peek(int i);      // nur aus dem Cache, blockiert nie lange
    std::vector<OutlineItem> outline();
    // Bild unter dem Punkt; out == nullptr: nur prüfen, ob dort eines liegt (ohne Dekodieren)
    bool image_at(int page, float x, float y, RawImage* out);

    // Anmerkungen (nur PDF). Koordinaten in pt, Ursprung oben links.
    bool can_annotate() const { return is_pdf; }
    bool add_markup(int page, int type, const std::vector<Rect>& rects, const float rgb[3], std::string& err);
    bool add_note(int page, float x, float y, const std::string& text, std::string& err);
    bool set_annot_text(int page, int num, const std::string& text, std::string& err);
    bool delete_annot(int page, int num, std::string& err);
    bool save(const std::string& target, std::string& err);   // target leer: eigene Datei
    // Seiten ändern: liefert ein neues Dokument (dieses bleibt unverändert, etwa für „Rückgängig“),
    // das noch nicht gespeichert ist. inserted: Zahl der eingefügten Seiten.
    std::shared_ptr<Document> with_pages(const PageOp& op, std::string& err, int* inserted = nullptr);
    // Die genannten Seiten als eigene PDF-Datei schreiben
    bool export_pages(const std::vector<int>& pages, const std::string& target, std::string& err);
    // Inhalt der Datei, wie er beim Öffnen war (nullptr: zu groß, es wird aus der Datei gelesen)
    std::shared_ptr<const std::string> bytes() const { return bytes_.load(); }

private:
    Document() = default;
    bool open_locked(fz_context* c, std::string& err, bool& need_pw, std::shared_ptr<const std::string> given = nullptr);
    fz_buffer* snapshot(fz_context* c);      // der jetzige Stand samt ungespeicherter Anmerkungen
    std::shared_ptr<const std::string> rebuild(const PageOp& op, std::string& err, int* inserted);
    int64_t disk_size_ = -1, disk_mtime_ = 0;       // Stand der Datei, aus der gelesen wird
    void note_disk();
    bool disk_changed() const;
    void measure(fz_context* c);
    void invalidate(int page);
    template <class F> bool edit(int page, std::string& err, F&& f);

    std::mutex mu_;                 // schützt doc_
    bool stale_ = false;            // doc_ passt nicht mehr zu einer Datei: nicht inkrementell speichern
    std::atomic<std::shared_ptr<const std::string>> bytes_;
    fz_document* doc_ = nullptr;
    pdf_document* pdf_ = nullptr;

    std::mutex cache_mu_;           // schützt cache_, lru_, ver_
    std::unordered_map<int, std::pair<std::shared_ptr<PageData>, std::list<int>::iterator>> cache_;
    std::list<int> lru_;
    std::vector<uint32_t> ver_;
};

// Rendert einen Ausschnitt (Gerätepixel) der Seite als RGB (3 Byte je Pixel, Zeilenlänge w*3).
// dpp: Gerätepixel je pt. Der Aufrufer gibt den Puffer mit free() frei. nullptr bei Fehler.
// cookie: setzt ein anderer Thread cookie->abort, bricht MuPDF das Rendern ab (Ergebnis nullptr)
unsigned char* render_tile(const PageData& pd, double dpp, int x, int y, int w, int h, bool invert,
                           fz_cookie* cookie = nullptr);

// Zeichen einer Seite für den Suchindex (siehe textindex.h); benutzt ein eigenes Dokument.
struct PageText;
class TextSource {
public:
    TextSource(const std::string& path, const std::string& password, std::shared_ptr<const std::string> bytes);
    ~TextSource();
    bool ok() const { return doc_ != nullptr; }
    std::shared_ptr<PageText> extract(int page);
private:
    fz_document* doc_ = nullptr;
    std::shared_ptr<const std::string> bytes_;
    struct FontNames;
    std::vector<fz_font*> kept_fonts_;
    std::unordered_map<void*, std::shared_ptr<FontNames>> font_names_;   // je Schrift: Glyphennamen
};

}  // namespace boarsview
