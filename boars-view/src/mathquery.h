// Suchtext verstehen: normaler Text, LaTeX ("\alpha^2", "\sum_{i=1}^n") oder Typst ("alpha^2",
// "sum_(i=1)^n"). Ein PDF enthält keinen Formel-Quelltext, sondern Zeichen an Positionen. Die
// Eingabe wird deshalb in einen kleinen Formelbaum übersetzt; daraus entstehen
//   * Varianten: mögliche Zeichenfolgen im PDF-Text ("α²", "α2" mit hochgestellter 2 ...),
//   * Atome: Teile, die einzeln gesucht und über ihre Lage auf der Seite verbunden werden
//     (Grenzen von Summen, Brüche, Wurzeln stehen im PDF-Text oft nicht hintereinander).
#pragma once
#include <memory>
#include "textindex.h"

namespace boarsview {

struct MNode {
    enum Kind { Sym, Space, Row, Sup, Sub, Frac, Sqrt, Big, Styled };
    Kind k = Sym;
    std::vector<std::u32string> alts;   // Sym, Big: Schreibweisen (die erste wird angezeigt)
    std::vector<MNode> kids;            // Row: Inhalt; Sup/Sub/Sqrt/Styled: [Argument]; Frac: [Zähler, Nenner]
    std::string name;                   // Styled: "bb", "cal", "frak", "pass"; Frac: "binom"; Space: "hard"
    std::u32string font_chars;          // Big: Buchstaben, mit denen TeX den Operator in CMEX setzt
    bool upright = false;               // Sym: Funktionsname/Text (nicht kursiv)
    bool mult = false;                  // Sym: Malzeichen mit mehreren Schreibweisen (siehe relax)
};

struct Variant {
    std::u32string s;                   // normalisiert, ohne Leerraum
    std::vector<int8_t> lv;             // Hoch-/Tiefstellung je Zeichen (LV_ANY: egal)
    bool whole = false;                 // nur freistehend suchen (kein Buchstabe direkt daneben)
};

struct Atom {
    std::vector<Variant> alts;
    bool whole = false;                 // kurze Buchstaben/Ziffern zuerst nur als ganzes Wort suchen
    int font = 0;                       // FONT_*: Zeichen dieser Schriftart zählen ebenfalls
    std::u32string font_chars;
    int8_t lv = 0;
    bool big = false;                   // großer Operator oder Wurzel (seltenes Ankerzeichen)
    int rel_to = -1;                    // Index des Atoms, an dem dieses hängt (Basis, Zähler, Wurzel)
    int rel = 0;                        // REL_*
    std::vector<MNode> nodes;
};

enum { REL_SCRIPT = 1, REL_AFTER = 2, REL_FRAC = 3, REL_STACK = 4, REL_INDEX = 5 };

enum class QueryMode { Auto, Text, Latex, Typst };

struct Query {
    bool math = false;
    bool case_sensitive = false;
    QueryMode used = QueryMode::Text;
    // Textsuche
    std::u32string text;
    std::vector<uint8_t> gaps;
    bool lead = false, trail = false;
    // Formelsuche
    MNode tree;
    std::vector<Variant> variants;
    std::vector<Atom> atoms, fine;
    std::string describe;               // "α² | α2" für die Anzeige
    // Auto: die Eingabe zusätzlich als Formel gedeutet (LaTeX oder Typst); wird neben dem Text
    // mitgesucht. Fehlt, wenn die Deutung nichts anderes ergibt als der Text selbst.
    std::shared_ptr<Query> formula;
    // Typst: a/b ist dort ein Bruch; im PDF kann aber auch wörtlich a/b stehen. Zweite Deutung.
    std::shared_ptr<Query> inline_slash;
    bool empty_all() const { return empty() && (!formula || formula->empty()); }
    bool empty() const { return math ? variants.empty() && atoms.empty() : text.empty(); }
};

Query parse_query(const std::string& raw, QueryMode mode, bool case_sensitive);

struct Hit {
    int page = 0;
    std::vector<Rect> rects;
    Rect uni;
    uint32_t g0 = 0, g1 = 0;            // Zeichenbereich (für den Textausschnitt in der Trefferliste)
};

void search_page(const PageText& pt, const Query& q, int page, std::vector<Hit>& out);

// Für die Formelvorschau: Unicode-Zeichen eines Buchstabens in Doppelstrich/Schreibschrift/Fraktur
char32_t styled_char(const std::string& style, char32_t c);

}  // namespace boarsview
