// Zeichen-Index: pro Seite alle Zeichen mit Lage, Grundlinie, Größe und Schrift; dazu der
// normalisierte Text (ohne Leerraum, Schreibvarianten vereinheitlicht) für die Suche.
// Der Index entsteht im Hintergrund-Thread und liegt nur im Speicher.
#pragma once
#include "pdfdoc.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <thread>

namespace boarsview {

// Platzhalter für Bausteine zusammengesetzter TeX-Pfeile (privater Unicode-Bereich)
enum : char32_t { PIECE_MAPSTO = 0xe000, PIECE_LHOOK = 0xe001, PIECE_RHOOK = 0xe002 };

// Ein Zeichen der Seite, 20 Byte. Lage und Größe sind als Festkommazahlen abgelegt – der Index hält
// jedes Zeichen des Dokuments im Speicher. Die Lage hat 16 Bit in Schritten von 1/16 pt (bis 4096 pt
// Seitenlänge); für größere Seiten (Plakate, Pläne) wird der Schritt je Seite verdoppelt, bis sie
// hineinpasst (coarse 1…3, bis 32768 pt). Die Größe hat 14 Bit in 1/16 pt, die oberen 2 Bit tragen coarse.
struct Glyph {
    char32_t c = 0;
    uint16_t font = 0;          // Index in PageText::fonts
    uint16_t line = 0;          // Zeilennummer auf der Seite (gekappt bei 65535)
    float x0() const { return q_[0] * unit(); }     // Rechteck in pt, y nach unten
    float y0() const { return q_[1] * unit(); }
    float x1() const { return q_[2] * unit(); }
    float y1() const { return q_[3] * unit(); }
    float base() const { return q_[4] * unit(); }   // Grundlinie (y)
    float size() const { return (q_[5] & 0x3fff) / 16.0f; }     // Schriftgröße
    // Schrittweite für eine Seite dieser Ausdehnung (pt)
    static int coarse_for(float extent) { return extent < 4090 ? 0 : extent < 8180 ? 1 : extent < 16360 ? 2 : 3; }
    void place(float x0, float y0, float x1, float y1, float base, float size, int coarse = 0) {
        float k = 16.0f / float(1 << coarse);
        const float v[5] = {x0 * k, y0 * k, x1 * k, y1 * k, base * k};
        for (int i = 0; i < 5; i++) q_[i] = std::isfinite(v[i]) ? (uint16_t)std::clamp(std::lround(v[i]), 0l, 65535l) : 0;
        long sz = std::isfinite(size) ? std::clamp(std::lround(size * 16), 0l, 0x3fffl) : 0;
        q_[5] = (uint16_t)(sz | (coarse << 14));
    }
private:
    float unit() const { return float(1 << (q_[5] >> 14)) / 16.0f; }
    uint16_t q_[6] = {};
};

struct TextLine {
    uint32_t first, last;       // Zeichenbereich [first, last)
    Rect box;
};

struct Match {                  // Fundstelle im Zeichenstrom
    uint32_t g0, g1;            // erstes und letztes Zeichen (einschließlich)
    Rect box;
    float base, size;           // Grundlinie und Größe des ersten Zeichens
};

struct PageText {
    std::vector<Glyph> g;               // Lesereihenfolge, Leerzeichen eingeschlossen
    std::vector<TextLine> lines;
    std::vector<std::string> fonts;     // Schriftnamen in Großbuchstaben
    std::vector<uint8_t> fclass;        // je Schrift: Bitmaske der FONT_*-Klassen (prepare)
    std::vector<Rect> rules;            // dünne waagerechte Linien (Bruchstriche)
    bool rule_between(const Rect& upper, const Rect& lower) const;

    // Normalisierter Text, in Kleinbuchstaben. Was ein Großbuchstabe war, steht in gap.
    std::u32string norm;
    std::vector<uint32_t> pos;          // Index in norm -> Index in g
    std::vector<uint8_t> gap;           // Bits 0–1: 1 Leerraum davor, 2 Trennstrich am Zeilenende davor; GAP_UPPER
    enum : uint8_t { GAP_MASK = 3, GAP_UPPER = 4 };
    // Derselbe Text ohne Malzeichen (·, *, ×): "ab" findet darin auch "a·b". Entsteht je Suche
    // und nur für die Umgebung der Malzeichen.
    struct Stream {
        std::u32string norm;
        std::vector<uint32_t> pos;
        std::vector<uint8_t> gap;
    };
    std::vector<uint32_t> mults;                // Stellen der Malzeichen in norm
    // reach: Länge des längsten Suchtexts. false: die Seite enthält keine Malzeichen
    bool without_mult(Stream& out, size_t reach) const;

    void prepare();
    Rect box(uint32_t first, uint32_t last) const;
    // Sucht q (schon normalisiert). spaced: Leerraum muss wie in qgap stehen (Wortsuche).
    // levels (optional, je Zeichen von q): Hoch-/Tiefstellung, wird an der Geometrie geprüft.
    void find(const std::u32string& q, const std::vector<uint8_t>* qgap, bool lead, bool trail,
              bool case_sensitive, bool whole, const std::vector<int8_t>* levels,
              std::vector<Match>& out, const Stream* in = nullptr, bool math_letters = false) const;
    bool has_math_letters = false;      // die Seite hat erkennbare Formelbuchstaben (prepare)
    void font_glyphs(int font_class, const std::u32string& chars, std::vector<Match>& out) const;
    bool math_letter(const Glyph& a) const;
    std::vector<Rect> line_rects(uint32_t first, uint32_t last) const;   // [first, last]

    // Textauswahl
    uint32_t caret_at(float x, float y) const;                  // Einfügeposition 0..g.size()
    void word_at(float x, float y, uint32_t& a, uint32_t& b) const;
    void line_at(float x, float y, uint32_t& a, uint32_t& b) const;
    std::vector<Rect> selection_rects(uint32_t a, uint32_t b) const;    // [a, b)
    std::string text(uint32_t a, uint32_t b) const;                     // [a, b), UTF-8
    void snippet(uint32_t g0, uint32_t g1, int context, std::string& pre, std::string& hit,
                 std::string& post) const;
};

enum { FONT_BIGOP = 1, FONT_BB = 2, FONT_CAL = 3, FONT_FRAK = 4, FONT_MATH = 5 };
enum : int8_t { LV_ANY = 100 };

// Normalisierung eines Suchtexts wie der Seitentext. levels wird (falls gegeben) mitgeführt.
void normalize_query(const std::u32string& in, const std::vector<int8_t>* lv_in, std::u32string& out,
                     std::vector<uint8_t>& gaps, std::vector<int8_t>* lv_out);
std::u32string to_u32(const std::string& s);
std::string to_u8(const std::u32string& s);

class SearchIndex {
public:
    SearchIndex(std::shared_ptr<Document> doc);
    ~SearchIndex();
    void stop();
    std::shared_ptr<const PageText> get(int page);          // nullptr: noch nicht fertig / nicht lesbar
    bool ready(int page);                                   // steht über die Seite etwas fest?
    std::shared_ptr<const PageText> wait(int page, const std::atomic<bool>& cancel);
    void prioritize(int first, int last);                   // sichtbare Seiten zuerst
    double progress() const { return n_ ? double(done_.load()) / n_ : 1.0; }
    bool finished() const { return done_.load() >= n_; }
    int truncated_at() const { return truncated_.load(); }  // erste nicht mehr erfasste Seite (ab 0), sonst -1

private:
    void run();
    std::string path_, password_;
    std::shared_ptr<const std::string> bytes_;
    int n_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<std::shared_ptr<const PageText>> pages_;
    std::vector<uint8_t> state_;        // 0 offen, 1 fertig, 2 fehlgeschlagen
    int prio_first_ = -1, prio_last_ = -1;
    std::atomic<int> done_{0}, truncated_{-1};
    std::atomic<bool> stop_{false};
    size_t chars_ = 0;
    std::thread thread_;
};

}  // namespace boarsview
