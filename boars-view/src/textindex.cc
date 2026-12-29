#include "textindex.h"
#include <malloc.h>

#include <glib.h>

#include <algorithm>
#include <chrono>

namespace boarsview {

static const size_t MAX_CHARS = 12'000'000;     // danach werden weitere Seiten nicht mehr indiziert

std::u32string to_u32(const std::string& s) {
    std::u32string out;
    const char* p = s.c_str();
    const char* end = p + s.size();
    while (p < end) {
        gunichar ch = g_utf8_get_char_validated(p, end - p);
        if (ch == (gunichar)-1 || ch == (gunichar)-2) { p++; continue; }
        out.push_back((char32_t)ch);
        p = g_utf8_next_char(p);
    }
    return out;
}

std::string to_u8(const std::u32string& s) {
    std::string out;
    char buf[8];
    for (char32_t ch : s) out.append(buf, g_unichar_to_utf8((gunichar)ch, buf));
    return out;
}

// ------------------------------------------------------------------ Normalisierung
// PDF-Text weicht je nach Erzeuger ab: Leerzeichen um Operatoren, mathematische Kursivbuchstaben
// (𝑥 statt x), Minus als − statt -, ϵ oder ε, Ligaturen ... Gesucht wird deshalb in einem
// vereinheitlichten Zeichenstrom ohne Leerraum.
static int unify(char32_t ch, char32_t out[4]) {
    switch (ch) {
        case 0x2212: case 0x2013: case 0x2010: case 0x2011: case 0x2012: case 0x2014: out[0] = '-'; return 1;
        case 0x22c5: case 0x2219: out[0] = 0xb7; return 1;
        case 0x2032: case 0x2019: case 0x2018: out[0] = '\''; return 1;
        case 0x201c: case 0x201d: case 0x201e: out[0] = '"'; return 1;
        case 0x2217: out[0] = '*'; return 1;
        case 0x2215: case 0x2044: out[0] = '/'; return 1;
        case 0x03f5: out[0] = 0x3b5; return 1;      // ϵ -> ε
        case 0x03d5: out[0] = 0x3c6; return 1;      // ϕ -> φ
        case 0x03d1: out[0] = 0x3b8; return 1;      // ϑ -> θ
        case 0x03f1: out[0] = 0x3c1; return 1;      // ϱ -> ρ
        case 0x03d6: out[0] = 0x3c0; return 1;      // ϖ -> π
        case 0x03f0: out[0] = 0x3ba; return 1;      // ϰ -> κ
        case 0x03c2: out[0] = 0x3c3; return 1;      // ς -> σ
        case 0x210e: out[0] = 'h'; return 1;
        case 0x210f: out[0] = 0x127; return 1;      // ℏ -> ħ
        case 0x2223: out[0] = '|'; return 1;
        case 0x2225: out[0] = 0x2016; return 1;     // ∥ -> ‖
        case 0x2218: out[0] = 0x25e6; return 1;     // ∘ -> ◦
        case 0x223c: out[0] = '~'; return 1;
        case 0x2329: case 0x3008: out[0] = 0x27e8; return 1;
        case 0x232a: case 0x3009: out[0] = 0x27e9; return 1;
        case 0x2205: case 0x2300: out[0] = 0x2205; return 1;
        case 0x2026: out[0] = out[1] = out[2] = '.'; return 3;
        case 0x2206: out[0] = 0x394; return 1;                      // ∆ (so kommt \Delta aus OT1-Schriften) -> Δ
        case 0xb5: out[0] = 0x3bc; return 1;                        // µ -> μ
        case 0x131: out[0] = 'i'; return 1;                         // ı, ȷ: Träger eines Akzents
        case 0x237: out[0] = 'j'; return 1;
        case 0x2c6: out[0] = '^'; return 1;                         // freistehend (Listing): das ASCII-Zeichen
        case 0x2dc: out[0] = '~'; return 1;
        // Schreibvarianten desselben Zeichens
        case 0x2a7d: case 0x2266: out[0] = 0x2264; return 1;        // ⩽ ≦ -> ≤
        case 0x2a7e: case 0x2267: out[0] = 0x2265; return 1;        // ⩾ ≧ -> ≥
        case 0x27f6: out[0] = 0x2192; return 1;                     // ⟶ -> →
        case 0x27f5: out[0] = 0x2190; return 1;                     // ⟵ -> ←
        case 0x27f7: out[0] = 0x2194; return 1;                     // ⟷ -> ↔
        case 0x27f9: out[0] = 0x21d2; return 1;                     // ⟹ -> ⇒
        case 0x27f8: out[0] = 0x21d0; return 1;                     // ⟸ -> ⇐
        case 0x27fa: out[0] = 0x21d4; return 1;                     // ⟺ -> ⇔
        case 0x27fc: out[0] = 0x21a6; return 1;                     // ⟼ -> ↦
        case 0x2236: out[0] = ':'; return 1;                        // ∶ -> :
        case 0x2254: out[0] = ':'; out[1] = '='; return 2;          // ≔ -> :=
        case 0x2216: out[0] = '\\'; return 1;                       // ∖ -> Rückstrich
        case 0x222c: out[0] = out[1] = 0x222b; return 2;                // ∬ = ∫∫ (TeX setzt zwei Zeichen)
        case 0x222d: out[0] = out[1] = out[2] = 0x222b; return 3;
        case 0x222f: out[0] = out[1] = 0x222e; return 2;
        case 0xf8eb: case 0xf8ec: case 0xf8ed: case 0xf8ee: case 0xf8ef: case 0xf8f0: case 0xf8f1: case 0xf8f2:
        case 0xf8f3: case 0xf8f4: case 0xf8f5: case 0xf8f6: case 0xf8f7: case 0xf8f8: case 0xf8f9: case 0xf8fa:
        case 0xf8fb: case 0xf8fc: case 0xf8fd: case 0xf8fe:       // Bausteine mehrteiliger Klammern
        case 0x00ad: case 0x200b: case 0x2061: case 0x2062: case 0x2063: case 0x2064: case 0xfeff:
        case 0x200c: case 0x200d:
        case 0xfe00: case 0xfe01: case 0xfe02: case 0xfe03: case 0xfe0e: case 0xfe0f:   // Variantenwähler
            return 0;
        // Ligaturen in T1-kodierten LaTeX-PDFs ohne ToUnicode
        case 0x1b: out[0] = 'f'; out[1] = 'f'; return 2;
        case 0x1c: out[0] = 'f'; out[1] = 'i'; return 2;
        case 0x1d: out[0] = 'f'; out[1] = 'l'; return 2;
        case 0x1e: out[0] = 'f'; out[1] = 'f'; out[2] = 'i'; return 3;
        case 0x1f: out[0] = 'f'; out[1] = 'f'; out[2] = 'l'; return 3;
    }
    out[0] = ch;
    return 1;
}

static int norm_char(char32_t ch, char32_t out[8]) {
    if (ch >= 0x1d400 && ch <= 0x1d7ff) {
        // Doppelstrich-, Schreibschrift- und Frakturbuchstaben bleiben eigene Zeichen
        // (\mathbb{A} soll nicht jedes A finden); fett/kursiv/serifenlos wird zum Grundbuchstaben.
        if ((ch >= 0x1d538 && ch <= 0x1d56b) || (ch >= 0x1d7d8 && ch <= 0x1d7e1) ||
            (ch >= 0x1d49c && ch <= 0x1d4cf) || (ch >= 0x1d504 && ch <= 0x1d537)) {
            out[0] = ch;
            return 1;
        }
        if ((ch >= 0x1d4d0 && ch <= 0x1d503) || (ch >= 0x1d56c && ch <= 0x1d59f)) {     // fett -> normal
            bool scr = ch < 0x1d504;
            out[0] = ch - (scr ? 0x34 : 0x68);
            // einige normale Buchstaben stehen aus historischen Gründen an anderer Stelle (ℬ, ℜ …)
            static const std::pair<char32_t, char32_t> holes[] = {
                {0x1d49d, 0x212c}, {0x1d4a0, 0x2130}, {0x1d4a1, 0x2131}, {0x1d4a3, 0x210b}, {0x1d4a4, 0x2110},
                {0x1d4a7, 0x2112}, {0x1d4a8, 0x2133}, {0x1d4ad, 0x211b}, {0x1d4ba, 0x212f}, {0x1d4bc, 0x210a},
                {0x1d4c4, 0x2134}, {0x1d506, 0x212d}, {0x1d50b, 0x210c}, {0x1d50c, 0x2111}, {0x1d515, 0x211c},
                {0x1d51d, 0x2128}};
            for (auto& h : holes)
                if (h.first == out[0]) out[0] = h.second;
            return 1;
        }
        gunichar buf[8];
        gsize n = g_unichar_fully_decompose((gunichar)ch, TRUE, buf, 8);
        int k = 0;
        for (gsize i = 0; i < n && k < 4; i++) {
            char32_t tmp[4];
            int m = unify((char32_t)buf[i], tmp);
            for (int j = 0; j < m && k < 8; j++) out[k++] = tmp[j];
        }
        return k;
    }
    if (ch >= 0xfb00 && ch <= 0xfb06) {
        gunichar buf[8];
        gsize n = g_unichar_fully_decompose((gunichar)ch, TRUE, buf, 8);
        for (gsize i = 0; i < n; i++) out[i] = (char32_t)buf[i];
        return (int)n;
    }
    return unify(ch, out);
}

static inline bool is_space(char32_t ch) {
    return ch == ' ' || ch == 0xa0 || ch == '\t' || ch == '\n' || ch == '\r' ||
           (ch >= 0x2000 && ch <= 0x200a) || ch == 0x202f || ch == 0x205f || ch == 0x3000;
}

static bool is_mult(char32_t c) { return c == 0xb7 || c == U'*' || c == 0xd7; }

static inline bool is_mark(char32_t ch) {
    return ch >= 0x300 && g_unichar_ismark((gunichar)ch);
}

// Freistehende Akzente (so setzt TeX mit OT1-Schriften Umlaute: erst "¨", dann "a") -> kombinierend
static char32_t spacing_accent(char32_t ch) {
    switch (ch) {
        case 0xa8: return 0x308;
        case 0xb4: return 0x301;
        case 0x60: return 0x300;
        case 0x2c6: case 0x5e: return 0x302;
        case 0x2dc: return 0x303;
        case 0x2c7: return 0x30c;
        case 0xb8: return 0x327;
        case 0x2da: return 0x30a;
        case 0xaf: return 0x304;
        case 0x2d8: return 0x306;
        case 0x2d9: return 0x307;
    }
    return 0;
}

static inline bool is_hyphen(char32_t ch) {
    return ch == '-' || ch == 0xad || ch == 0x2010 || ch == 0x2011;
}

static uint8_t font_class(const std::string& n) {
    auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
    uint8_t m = 0;
    size_t p = n.find("MEX");
    if ((p != std::string::npos && p + 3 < n.size() && isdigit((unsigned char)n[p + 3])) ||
        has("MATHEXT") || has("MATH-EXT") || has("EXTENSION"))
        m |= 1 << FONT_BIGOP;
    if (has("MSBM") || has("BBOLD") || has("BLACKBOARD") || has("DOUBLESTRUCK") || has("DSROM") || has("BBM"))
        m |= 1 << FONT_BB;
    if (has("CMSY") || has("TXSY") || has("PXSY") || has("RSFS") || has("EUSM") || has("CALLIG") || has("MATHSCR") || has("MSAM") ||
        has("MATHSY") || has("SCRIPT"))
        m |= 1 << FONT_CAL;
    if (has("EUFM") || has("FRAK")) m |= 1 << FONT_FRAK;
    // Schriften für Formelbuchstaben (kursiv): CMMI, LMMI, NewTXMI, MathTime, Euler, …Math
    if (has("CMMI") || has("LMMI") || has("TXMI") || has("PXMI") || has("MTMI") || has("EURM") || has("EURB") || has("MATH"))
        m |= 1 << FONT_MATH;
    return m;
}

// Buchstabe, der erkennbar zu einer Formel gehört (Formelschrift oder Unicode-Formelbuchstabe)
bool PageText::math_letter(const Glyph& a) const {
    if (a.c >= 0x1d400 && a.c <= 0x1d7ff) return true;
    if (a.c >= 0x370 && a.c <= 0x3ff) return true;
    return g_unichar_isalpha((gunichar)a.c) && a.font < fclass.size() && (fclass[a.font] & (1 << FONT_MATH));
}

void PageText::prepare() {
    size_t n = g.size();
    norm.clear();
    pos.clear();
    gap.clear();
    mults.clear();
    fclass.clear();
    for (auto& f : fonts) fclass.push_back(font_class(f));
    has_math_letters = false;
    for (size_t i = 0; i < n && !has_math_letters; i++)
        has_math_letters = math_letter(g[i]);
    norm.reserve(n);
    pos.reserve(n);
    gap.reserve(n);
    uint8_t pending_gap = 0;
    bool glue = false;          // Trennstrich am Zeilenende: das nächste Zeichen schließt direkt an
    // Kombinierende Akzente stehen laut Unicode hinter ihrem Buchstaben (so schreibt sie Typst);
    // LuaTeX und pdfTeX (\vec) legen sie davor ab, LuaTeX mit einer Lücke dazwischen. An der Lage
    // ist das nicht zu unterscheiden, wohl aber an der Schrift: Akzent und Buchstabe kommen aus
    // der Formelschrift, der Text daneben meist nicht. Je Seite entscheidet, was eindeutig ist.
    auto mark_base = [&](size_t i) -> size_t {      // Buchstabe hinter dem Akzent i, sonst n
        size_t j = i + 1;
        if (j < n && is_space(g[j].c) && g[j].x1() - g[j].x0() < 0.6f * g[i].size()) j++;
        if (j < n && g[j].line == g[i].line && !is_space(g[j].c) && g[j].x0() - g[i].x0() < g[i].size()) return j;
        return n;
    };
    int pre = 0, post = 0;
    for (size_t i = 0; i < n; i++) {
        if (!is_mark(g[i].c)) continue;
        size_t j = mark_base(i);
        bool nf = j < n && g[j].font == g[i].font;
        bool pf = i > 0 && !is_space(g[i - 1].c) && g[i - 1].line == g[i].line && g[i - 1].font == g[i].font;
        if (nf && !pf) pre++;
        if (pf && !nf) post++;
    }
    bool prefix_marks = pre > post;
    for (size_t i = 0; i < n; i++) {
        char32_t ch = g[i].c;
        if (i > 0 && g[i].line != g[i - 1].line && !glue) pending_gap = 1;
        if (glue) pending_gap = 2;      // hier stand ein Trennstrich am Zeilenende
        glue = false;
        if (is_space(ch)) {
            pending_gap = 1;
            continue;
        }
        if (is_hyphen(ch) && i + 1 < n && g[i + 1].line != g[i].line && g_unichar_islower((gunichar)g[i + 1].c)) {
            glue = true;        // "Zusammen-" + "hang" -> "Zusammenhang"
            continue;
        }
        // Wortgrenze, die MuPDF nicht meldet: LuaLaTeX setzt hinter einer Formel im Fließtext das
        // nächste Wort in anderer Schrift mit Abstand, aber ohne Leerzeichen ("gh omitted").
        if (i > 0 && !pending_gap && g[i].font != g[i - 1].font && g[i].line == g[i - 1].line &&
            g[i].x0() - g[i - 1].x1() > 0.25f * std::max(g[i].size(), g[i - 1].size()) &&
            g_unichar_isalnum((gunichar)ch) && g_unichar_isalnum((gunichar)g[i - 1].c))
            pending_gap = 1;
        if (ch == '=' && i + 1 < n && g[i + 1].c == 0x338) {        // "=" + Schrägstrich dahinter
            norm.push_back(0x2260);
            pos.push_back((uint32_t)i);
            gap.push_back(pending_gap);
            pending_gap = 0;
            i++;
            continue;
        }
        if (ch == 0x338) {
            // TeX setzt \not vor das Zeichen, oft mit einem schmalen Leerraum dazwischen: "̸ =" ist ≠,
            // "̸ ∈" ist ∉. Der Schrägstrich selbst hat keine Breite; die Fundstelle ist das Zeichen.
            size_t j = mark_base(i);
            char32_t b[8];
            gunichar comp;
            if (j < n && norm_char(g[j].c, b) == 1 && g_unichar_compose((gunichar)b[0], 0x338, &comp)) {
                norm.push_back((char32_t)comp);
                pos.push_back((uint32_t)j);
                gap.push_back(pending_gap);
                pending_gap = 0;
                i = j;
                continue;
            }
        }
        if (ch == PIECE_MAPSTO || ch == PIECE_LHOOK) {      // Strich/Haken + (−) + → ergibt ↦ / ↪
            size_t j = i + 1;
            while (j < n && j < i + 4 && g[j].line == g[i].line && (is_space(g[j].c) || g[j].c == 0x2212 || g[j].c == '-')) j++;
            if (j < n && g[j].line == g[i].line && (g[j].c == 0x2192 || g[j].c == 0x27f6)) {
                norm.push_back(ch == PIECE_MAPSTO ? 0x21a6 : 0x21aa);
                pos.push_back((uint32_t)j);
                gap.push_back(pending_gap);
                pending_gap = 0;
                i = j;
            }
            continue;
        }
        if (ch == PIECE_RHOOK) {                            // ← + Haken ergibt ↩
            if (!norm.empty() && norm.back() == 0x2190) norm.back() = 0x21a9;
            continue;
        }
        // Akzent vor seinem Buchstaben: freistehend ("¨" + "a", so setzt TeX mit OT1-Schriften
        // Umlaute und Formelakzente) oder kombinierend. Im Index steht immer das zusammengesetzte
        // Zeichen oder, wenn es keines gibt (f̂), Buchstabe + kombinierender Akzent.
        char32_t acc = spacing_accent(ch);
        size_t bi = n;      // Index des Buchstabens
        if (acc) {
            // freistehend nur, wenn er wirklich über dem Buchstaben steht (nicht `echo` oder 2^i im Listing)
            if (i + 1 < n && g[i + 1].line == g[i].line && !is_space(g[i + 1].c) &&
                g[i + 1].x0() < g[i].x1() - 0.4f * (g[i].x1() - g[i].x0())) bi = i + 1;
        } else if (prefix_marks && is_mark(ch)) {
            acc = ch;
            bi = mark_base(i);
        }
        if (bi < n) {
            char32_t b[8];
            if (norm_char(g[bi].c, b) == 1 && !is_mark(b[0])) {
                gunichar comp;
                bool composed = g_unichar_compose((gunichar)b[0], (gunichar)acc, &comp);
                norm.push_back(composed ? (char32_t)comp : b[0]);
                pos.push_back((uint32_t)bi);
                gap.push_back(pending_gap);
                pending_gap = 0;
                if (!composed) {            // beide zeigen auf den Buchstaben: pos bleibt aufsteigend
                    norm.push_back(acc);
                    pos.push_back((uint32_t)bi);
                    gap.push_back(0);
                }
                i = bi;
                continue;
            }
        } else if (!norm.empty() && !pending_gap && is_mark(ch)) {      // "o" + ¨ -> "ö"
            gunichar comp;
            if (g_unichar_compose((gunichar)norm.back(), (gunichar)ch, &comp)) {
                norm.back() = (char32_t)comp;
                continue;
            }
        }
        char32_t buf[8];
        int m = norm_char(ch, buf);
        for (int j = 0; j < m; j++) {
            norm.push_back(buf[j]);
            pos.push_back((uint32_t)i);
            gap.push_back(pending_gap);
            pending_gap = 0;
        }
    }
    // Nur die kleingeschriebene Fassung bleibt; was groß war, merkt sich ein Bit in gap
    for (size_t i = 0; i < norm.size(); i++) {
        char32_t lo = (char32_t)g_unichar_tolower((gunichar)norm[i]);
        if (lo != norm[i]) gap[i] |= GAP_UPPER;
        norm[i] = lo;
        if (is_mult(lo)) mults.push_back((uint32_t)i);
    }
    mults.shrink_to_fit();
    norm.shrink_to_fit();
    pos.shrink_to_fit();
    gap.shrink_to_fit();
    g.shrink_to_fit();
    lines.shrink_to_fit();
    rules.shrink_to_fit();
}

void normalize_query(const std::u32string& in, const std::vector<int8_t>* lv_in, std::u32string& out,
                     std::vector<uint8_t>& gaps, std::vector<int8_t>* lv_out) {
    out.clear();
    gaps.clear();
    if (lv_out) lv_out->clear();
    uint8_t pending_gap = 0;
    size_t n = in.size();
    for (size_t i = 0; i < n; i++) {
        char32_t ch = in[i];
        int8_t lv = lv_in ? (*lv_in)[i] : 0;
        if (is_space(ch)) {
            pending_gap = 1;
            continue;
        }
        char32_t buf[8];
        int m;
        char32_t nx = i + 1 < n ? in[i + 1] : 0;
        gunichar neg;
        char32_t nb[8];
        if ((ch == 0x338 && nx == '=') || (ch == '=' && nx == 0x338)) {
            buf[0] = 0x2260;
            m = 1;
            i++;
        } else if (ch == 0x338 && nx && norm_char(nx, nb) == 1 && g_unichar_compose((gunichar)nb[0], 0x338, &neg)) {
            buf[0] = (char32_t)neg;     // \not\in -> ∉
            m = 1;
            i++;
        } else if (!out.empty() && is_mark(ch)) {
            gunichar comp;
            if (g_unichar_compose((gunichar)out.back(), (gunichar)ch, &comp)) {
                out.back() = (char32_t)comp;
                continue;
            }
            m = norm_char(ch, buf);
        } else {
            m = norm_char(ch, buf);
        }
        for (int j = 0; j < m; j++) {
            out.push_back(buf[j]);
            gaps.push_back(pending_gap);
            if (lv_out) lv_out->push_back(lv);
            pending_gap = 0;
        }
    }
}

// ------------------------------------------------------------------ Suche
Rect PageText::box(uint32_t first, uint32_t last) const {
    Rect r{1e9f, 1e9f, -1e9f, -1e9f};
    bool found = false;
    for (uint32_t k = first; k <= last && k < g.size(); k++) {
        const Glyph& a = g[k];
        if ((a.x1() > a.x0() || a.y1() > a.y0()) && !is_space(a.c)) {
            r.join(Rect{a.x0(), a.y0(), a.x1(), a.y1()});
            found = true;
        }
    }
    if (!found && first < g.size()) r = Rect{g[first].x0(), g[first].y0(), g[first].x1(), g[first].y1()};
    return r;
}

void PageText::find(const std::u32string& q, const std::vector<uint8_t>* qgap, bool lead, bool trail,
                    bool case_sensitive, bool whole, const std::vector<int8_t>* levels,
                    std::vector<Match>& out, const Stream* in, bool math_letters) const {
    const std::u32string& hay = in ? in->norm : norm;
    const std::vector<uint32_t>& pos = in ? in->pos : this->pos;
    const std::vector<uint8_t>& gaps = in ? in->gap : this->gap;
    auto gap = [&](size_t i) { return gaps[i] & GAP_MASK; };
    size_t count = q.size();
    if (!count || count > hay.size()) return;
    // Der Seitentext ist kleingeschrieben; Groß/Klein wird bei Bedarf am Treffer nachgeprüft
    std::u32string needle_store = q;
    std::vector<uint8_t> upper(count, 0);
    for (size_t j = 0; j < count; j++) {
        needle_store[j] = (char32_t)g_unichar_tolower((gunichar)q[j]);
        upper[j] = needle_store[j] != q[j] ? GAP_UPPER : 0;
    }
    const std::u32string* needle = &needle_store;
    // Griechische Buchstaben sind Formelzeichen: Δ und δ bedeuten Verschiedenes, auch wenn sonst
    // Groß/Klein egal ist.
    auto greek = [](char32_t c) { return c >= 0x370 && c <= 0x3ff; };
    bool any_greek = std::any_of(needle_store.begin(), needle_store.end(), greek);
    auto same_case = [&](size_t k) {
        for (size_t j = 0; j < count; j++)
            if ((case_sensitive || greek(needle_store[j])) && (gaps[k + j] & GAP_UPPER) != upper[j]) return false;
        return true;
    };
    // Wortsuche: Leerzeichen müssen dort stehen, wo sie im Suchtext stehen – aber nur zwischen
    // Buchstaben/Ziffern. Um Satz- und Rechenzeichen setzt jedes Dokument sie anders ("x=1" soll
    // "x = 1" finden und umgekehrt).
    auto word = [](char32_t c) { return g_unichar_isalnum((gunichar)c); };
    if (qgap && needle->find(U'-') != std::u32string::npos) {
        // "well-known" soll auch das am Zeilenende getrennte "well-⏎known" finden: dort fehlt der
        // Strich im Zeichenstrom, die Stelle ist mit gap == 2 markiert.
        std::u32string bare;
        std::vector<uint8_t> bgap, cut, bupper;
        for (size_t j = 0; j < count; j++) {
            if ((*needle)[j] == U'-' && j > 0 && j + 1 < count) { if (!cut.empty()) cut.back() = 1; continue; }
            bare.push_back((*needle)[j]);
            bgap.push_back((*qgap)[j]);
            bupper.push_back(upper[j]);
            cut.push_back(0);
        }
        // cut[j] == 1: hinter Zeichen j stand im Suchtext ein Strich
        size_t bn = bare.size();
        for (size_t k = hay.find(bare); bn > 1 && bn < count && k != std::u32string::npos; k = hay.find(bare, k + 1)) {
            bool ok = true, any = false;
            for (size_t j = 0; j < bn && ok && case_sensitive; j++) ok = (gaps[k + j] & GAP_UPPER) == bupper[j];
            if (ok && lead && k > 0 && !gap(k) && word(hay[k - 1]) && word(hay[k])) ok = false;
            if (ok && trail && k + bn < hay.size() && !gap(k + bn) && word(hay[k + bn - 1]) && word(hay[k + bn])) ok = false;
            for (size_t j = 1; j < bn && ok; j++) {
                bool glued = gap(k + j) == 2;
                if (cut[j - 1]) { any = any || glued; continue; }      // Strich oder Trennung: beides recht
                ok = !glued && (gap(k + j) == bgap[j] || !word(hay[k + j - 1]) || !word(hay[k + j]));
            }
            if (!ok || !any) continue;      // ohne Trennstelle findet es die normale Suche unten
            uint32_t first = pos[k], last = pos[k + bn - 1];
            out.push_back(Match{first, last, box(first, last), g[first].base(), g[first].size()});
        }
    }
    size_t start = 0;
    while (true) {
        size_t k = hay.find(*needle, start);
        if (k == std::u32string::npos) return;
        start = k + 1;
        if ((case_sensitive || any_greek) && !same_case(k)) continue;
        if (in) {       // im Text ohne Malzeichen zählt nur, was über ein entferntes Zeichen hinweg reicht
            bool spans = false;
            for (size_t j = 1; j < count && !spans; j++) spans = gap(k + j) == 3;
            if (!spans) continue;
        }
        if (qgap) {
            bool ok = true;
            for (size_t j = 1; j < count && ok; j++)
                ok = gap(k + j) == 3 || (gap(k + j) == 1) == ((*qgap)[j] == 1) || !word(hay[k + j - 1]) || !word(hay[k + j]);
            if (!ok) continue;
            if (lead && k > 0 && !gap(k) && word(hay[k - 1]) && word(hay[k])) continue;
            if (trail && k + count < hay.size() && !gap(k + count) && word(hay[k + count - 1]) && word(hay[k + count])) continue;
        }
        uint32_t first = pos[k], last = pos[k + count - 1];
        while (last + 1 < g.size() && is_mark(g[last + 1].c)) last++;
        if (whole) {
            // Wortgrenze: kein Buchstabe/keine Ziffer direkt daneben. Hoch-/Tiefgestelltes und
            // deutlich Entferntes gehört nicht zum selben Wort ("x" in "x²" steht frei).
            auto joined = [&](long i, uint32_t self) {
                if (i < 0 || i >= (long)g.size() || !g_unichar_isalnum((gunichar)g[i].c)) return false;
                const Glyph& a = g[i];
                const Glyph& b = g[self];
                float sz = std::max({a.size(), b.size(), 1.0f});
                float gapx = i < (long)self ? b.x0() - a.x1() : a.x0() - b.x1();
                return fabsf(a.base() - b.base()) < 0.12f * sz && std::min(a.size(), b.size()) > 0.8f * sz &&
                       gapx < 0.3f * sz && gapx > -0.8f * sz;
            };
            if (joined((long)first - 1, first) || joined((long)last + 1, last)) continue;
        }
        // "i·n" ohne Malzeichen ist "in" – aber nur als Formel, nicht das Wort im Fließtext. Wo die
        // Seite Formelbuchstaben erkennen lässt, müssen die Buchstaben des Treffers welche sein.
        if (math_letters && !in && has_math_letters) {
            bool ok = true;
            for (size_t j = 0; j < count && ok; j++) {
                const Glyph& a = g[pos[k + j]];
                ok = !g_unichar_isalpha((gunichar)a.c) || math_letter(a);
            }
            if (!ok) continue;
        }
        if (levels) {   // Hoch-/Tiefgestelltes muss auch auf der Seite höher/tiefer stehen
            bool ok = true;
            for (size_t j = 1; j < count && ok; j++) {
                int la = (*levels)[j - 1], lb = (*levels)[j];
                if (la == LV_ANY || lb == LV_ANY || la == lb) continue;
                const Glyph& ga = g[pos[k + j - 1]];
                const Glyph& gb = g[pos[k + j]];
                float sz = std::max({ga.size(), gb.size(), 1.0f});
                float up = ga.base() - gb.base();       // > 0: das zweite Zeichen steht höher
                float gapx = gb.x0() - ga.x1();         // und es schließt rechts an (kein Zeilenwechsel)
                // über ein weggelassenes Malzeichen hinweg ist der Abstand entsprechend größer
                ok = (lb > la ? up > 0.10f * sz : up < -0.05f * sz) && fabsf(up) < 1.5f * sz &&
                     gapx > -1.2f * sz && gapx < (gap(k + j) == 3 ? 2.5f : 1.0f) * sz;
            }
            if (!ok) continue;
        }
        out.push_back(Match{first, last, box(first, last), g[first].base(), g[first].size()});
    }
}

bool PageText::rule_between(const Rect& upper, const Rect& lower) const {
    float cu = (upper.x0 + upper.x1) / 2, cl = (lower.x0 + lower.x1) / 2;
    float em = std::max({upper.h(), lower.h(), 4.0f});
    // Füllen die Zeichen auf Höhe von `band` die Breite des Strichs lückenlos? Über und unter einem
    // Bruchstrich tut das mindestens eine Seite (die längere); bei der Linie einer Tabelle stehen
    // auf beiden Seiten Zellen mit Abstand.
    auto filled = [&](const Rect& r, const Rect& band) {
        std::vector<std::pair<float, float>> xs;
        float size = 4;
        for (auto& ln : lines) {
            if (ln.box.y1 < band.y0 || ln.box.y0 > band.y1 || ln.box.x1 < r.x0 || ln.box.x0 > r.x1) continue;
            for (uint32_t k = ln.first; k < ln.last; k++) {
                const Glyph& a = g[k];
                float mid = (a.y0() + a.y1()) / 2;
                if (is_space(a.c) || a.x1() <= a.x0() || mid < band.y0 || mid > band.y1 || a.x1() < r.x0 || a.x0() > r.x1) continue;
                xs.push_back({a.x0(), a.x1()});
                size = std::max(size, a.size());
            }
        }
        std::sort(xs.begin(), xs.end());
        float at = r.x0, limit = 0.9f * size;
        for (auto& x : xs) {
            if (x.first - at > limit) return false;
            at = std::max(at, x.second);
        }
        return r.x1 - at <= limit;
    };
    for (auto& r : rules)
        if (r.y0 > upper.y0 && r.y1 < lower.y1 && r.x0 <= std::min(cu, cl) + 0.5f && r.x1 >= std::max(cu, cl) - 0.5f &&
            r.y0 - upper.y1 < 1.2f * em && lower.y0 - r.y1 < 1.2f * em && (filled(r, upper) || filled(r, lower)))
            return true;
    return false;
}

// Fette aufrechte Schrift: viele Texte setzen Zahlbereiche als fettes Z, Q, R statt mit Doppelstrich.
static bool bold_upright(const std::string& n) {
    auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
    if (has("ITAL") || has("OBLI") || has("SLANT") || has("BXTI") || has("BXSL") || has("MIB") || has("BSY")) return false;
    return has("BX") || has("BOLD") || has("-BD") || has("DEMI") || has("HEAVY");
}

void PageText::font_glyphs(int cls, const std::u32string& chars, std::vector<Match>& out) const {
    std::vector<uint8_t> mask(fonts.size());     // 1: Schrift der Klasse, 2: fett (nur für Doppelstrich)
    bool any = false;
    for (size_t i = 0; i < fonts.size(); i++) {
        mask[i] = (font_class(fonts[i]) & (1 << cls)) ? 1 : (cls == FONT_BB && bold_upright(fonts[i])) ? 2 : 0;
        any = any || mask[i];
    }
    if (!any) return;
    // Ein fetter Buchstabe zählt nur einzeln stehend, nicht als Teil eines fett gesetzten Wortes.
    auto in_word = [&](uint32_t k, uint32_t other) {
        const Glyph& a = g[k];
        const Glyph& b = g[other];
        if (b.font != a.font || b.line != a.line || !g_unichar_isalpha(b.c)) return false;
        float gapx = other < k ? a.x0() - b.x1() : b.x0() - a.x1();
        return gapx < 0.18f * a.size() && std::abs(b.size() - a.size()) < 0.1f * a.size();
    };
    for (uint32_t k = 0; k < g.size(); k++) {
        const Glyph& a = g[k];
        if (!mask[a.font] || chars.find(a.c) == std::u32string::npos || !(a.x1() > a.x0() || a.y1() > a.y0())) continue;
        if (mask[a.font] == 2 && ((k > 0 && in_word(k, k - 1)) || (k + 1 < g.size() && in_word(k, k + 1)))) continue;
        out.push_back(Match{k, k, Rect{a.x0(), a.y0(), a.x1(), a.y1()}, a.base(), a.size()});
    }
}

std::vector<Rect> PageText::line_rects(uint32_t first, uint32_t last) const {
    std::vector<Rect> out;
    if (g.empty()) return out;
    last = std::min<uint32_t>(last, (uint32_t)g.size() - 1);
    uint32_t k = first;
    while (k <= last) {
        uint32_t e = k;
        while (e + 1 <= last && g[e + 1].line == g[k].line) e++;
        Rect r = box(k, e);
        if (r.x1 > r.x0 && r.y1 > r.y0) out.push_back(r);
        k = e + 1;
    }
    return out;
}

// ------------------------------------------------------------------ Textauswahl
static int nearest_line(const std::vector<TextLine>& lines, float x, float y) {
    int best = -1;
    float best_d = 1e30f;
    for (size_t i = 0; i < lines.size(); i++) {
        const Rect& b = lines[i].box;
        float dy = y < b.y0 ? b.y0 - y : (y > b.y1 ? y - b.y1 : 0);
        float dx = x < b.x0 ? b.x0 - x : (x > b.x1 ? x - b.x1 : 0);
        float d = dy * 4 + dx;
        if (d < best_d) { best_d = d; best = (int)i; }
    }
    return best;
}

uint32_t PageText::caret_at(float x, float y) const {
    int li = nearest_line(lines, x, y);
    if (li < 0) return 0;
    const TextLine& l = lines[li];
    for (uint32_t k = l.first; k < l.last; k++)
        if (x < (g[k].x0() + g[k].x1()) * 0.5f) return k;
    return l.last;
}

void PageText::word_at(float x, float y, uint32_t& a, uint32_t& b) const {
    a = b = 0;
    int li = nearest_line(lines, x, y);
    if (li < 0) return;
    const TextLine& l = lines[li];
    uint32_t k = l.first;
    for (uint32_t i = l.first; i < l.last; i++)
        if (x >= g[i].x0()) k = i;
    auto wordch = [&](uint32_t i) { return g_unichar_isalnum((gunichar)g[i].c) || is_mark(g[i].c); };
    a = k;
    b = k + 1;
    if (!wordch(k)) return;
    while (a > l.first && wordch(a - 1)) a--;
    while (b < l.last && wordch(b)) b++;
}

void PageText::line_at(float x, float y, uint32_t& a, uint32_t& b) const {
    a = b = 0;
    int li = nearest_line(lines, x, y);
    if (li < 0) return;
    a = lines[li].first;
    b = lines[li].last;
}

std::vector<Rect> PageText::selection_rects(uint32_t a, uint32_t b) const {
    std::vector<Rect> out;
    if (a >= b) return out;
    // erste Zeile, die den Bereich berührt (Zeilen sind nach Zeichenindex geordnet)
    auto it = std::upper_bound(lines.begin(), lines.end(), a,
                               [](uint32_t v, const TextLine& l) { return v < l.last; });
    for (; it != lines.end() && it->first < b; ++it) {
        uint32_t s = std::max(a, it->first), e = std::min(b, it->last);
        if (s >= e) continue;
        Rect r{1e9f, it->box.y0, -1e9f, it->box.y1};
        for (uint32_t k = s; k < e; k++) {
            r.x0 = std::min(r.x0, g[k].x0());
            r.x1 = std::max(r.x1, g[k].x1());
        }
        if (r.x1 > r.x0) out.push_back(r);
    }
    return out;
}

std::string PageText::text(uint32_t a, uint32_t b) const {
    std::string out;
    char buf[8];
    b = std::min<uint32_t>(b, (uint32_t)g.size());
    for (uint32_t k = a; k < b; k++) {
        if (k > a && g[k].line != g[k - 1].line) {
            while (!out.empty() && out.back() == ' ') out.pop_back();
            out.push_back('\n');
        }
        char32_t ch = g[k].c;
        if (ch < 0x20 && ch != '\t') {
            char32_t tmp[4];
            int m = unify(ch, tmp);         // Ligatur-Steuerzeichen ausschreiben
            for (int j = 0; j < m; j++)
                if (tmp[j] >= 0x20) out.append(buf, g_unichar_to_utf8((gunichar)tmp[j], buf));
            continue;
        }
        if (ch == PIECE_MAPSTO || ch == PIECE_LHOOK) {      // Strich/Haken + → : als ein Zeichen ausgeben
            uint32_t j = k + 1;
            while (j < b && j < k + 4 && g[j].c != 0x2192 && g[j].c != 0x27f6) j++;
            if (j < b && j < k + 4) {
                out.append(buf, g_unichar_to_utf8(ch == PIECE_MAPSTO ? 0x21a6 : 0x21aa, buf));
                k = j;
            }
            continue;
        }
        if (ch == PIECE_RHOOK || (ch >= 0xf8eb && ch <= 0xf8fe)) continue;     // Bausteine ohne eigene Bedeutung
        out.append(buf, g_unichar_to_utf8((gunichar)ch, buf));
    }
    return out;
}

void PageText::snippet(uint32_t g0, uint32_t g1, int context, std::string& pre, std::string& hit,
                       std::string& post) const {
    auto flat = [&](uint32_t a, uint32_t b) {
        std::string s = text(a, b);
        for (auto& ch : s)
            if (ch == '\n') ch = ' ';
        return s;
    };
    if (g.empty()) return;
    g1 = std::min<uint32_t>(g1, (uint32_t)g.size() - 1);
    g0 = std::min(g0, g1);
    // zusammengesetzter Pfeil: der Baustein davor gehört zum Treffer
    for (uint32_t k = g0; k > 0 && k + 3 > g0; k--) {
        if (g[k - 1].c == PIECE_MAPSTO || g[k - 1].c == PIECE_LHOOK) { g0 = k - 1; break; }
        if (!is_space(g[k - 1].c) && g[k - 1].c != 0x2212 && g[k - 1].c != '-') break;
    }
    uint32_t a = g0 > (uint32_t)context ? g0 - context : 0;
    uint32_t b = std::min<uint32_t>((uint32_t)g.size(), g1 + 1 + context);
    while (a > 0 && a < g0 && !is_space(g[a - 1].c)) a++;          // am Wortanfang beginnen
    pre = flat(a, g0);
    hit = flat(g0, g1 + 1);
    post = flat(g1 + 1, b);
    if (a > 0) pre = "…" + pre;
    if (b < g.size()) post += "…";
}

// ------------------------------------------------------------------ Index
SearchIndex::SearchIndex(std::shared_ptr<Document> doc)
    : path_(doc->path), password_(doc->password), bytes_(doc->bytes()), n_(doc->n) {
    pages_.resize(n_);
    state_.assign(n_, 0);
    thread_ = std::thread([this] { run(); });
}

SearchIndex::~SearchIndex() {
    stop();
    if (thread_.joinable()) thread_.join();
}

void SearchIndex::stop() {
    stop_ = true;
    cv_.notify_all();
}

std::shared_ptr<const PageText> SearchIndex::get(int page) {
    if (page < 0 || page >= n_) return nullptr;
    std::lock_guard<std::mutex> lk(mu_);
    return pages_[page];
}

bool SearchIndex::ready(int page) {
    std::lock_guard<std::mutex> lk(mu_);
    return page < 0 || page >= (int)state_.size() || state_[page] != 0;
}

std::shared_ptr<const PageText> SearchIndex::wait(int page, const std::atomic<bool>& cancel) {
    std::unique_lock<std::mutex> lk(mu_);
    if (page < 0 || page >= (int)state_.size()) return nullptr;
    while (state_[page] == 0 && !cancel && !stop_) cv_.wait_for(lk, std::chrono::milliseconds(40));
    return pages_[page];
}

void SearchIndex::prioritize(int first, int last) {
    std::lock_guard<std::mutex> lk(mu_);
    prio_first_ = std::max(0, first);
    prio_last_ = std::min(n_ - 1, last);
}

void SearchIndex::run() {
    use_private_context();      // kein Gedränge mit den Render-Threads um MuPDFs Sperren
    {
    // den Dateiinhalt nur so lange festhalten, wie gelesen wird (nach einem Speichern gäbe es ihn sonst doppelt)
    TextSource src(path_, password_, std::move(bytes_));
    int cursor = 0;
    while (!stop_) {
        int page = -1;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (int i = prio_first_; i >= 0 && i <= prio_last_; i++)
                if (state_[i] == 0) { page = i; break; }
            if (page < 0) {
                while (cursor < n_ && state_[cursor] != 0) cursor++;
                page = cursor < n_ ? cursor : -1;
            }
        }
        if (page < 0) break;
        std::shared_ptr<PageText> pt;
        if (src.ok() && chars_ <= MAX_CHARS) {
            pt = src.extract(page);
            if (pt) {
                pt->prepare();
                chars_ += pt->g.size();
            }
        } else if (src.ok()) {
            int was = truncated_.load();
            if (was < 0 || page < was) truncated_ = page;
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            pages_[page] = pt;
            state_[page] = pt ? 1 : 2;
        }
        done_++;
        cv_.notify_all();
    }
    }
    cv_.notify_all();
#ifdef __GLIBC__
    malloc_trim(0);     // was MuPDF beim Aufbau gebraucht hat, an das System zurückgeben
#endif
}

// Nur die Umgebung der Malzeichen (je reach Zeichen davor und dahinter), Abschnitte durch ein
// Zeichen getrennt, das in keinem Suchtext vorkommt: so kostet der zweite Durchgang fast nichts.
bool PageText::without_mult(Stream& out, size_t reach) const {
    if (mults.empty()) return false;
    out.norm.clear();
    out.pos.clear();
    out.gap.clear();
    size_t done = 0;        // bis hierhin ist norm schon übernommen
    uint8_t carry = 0;
    for (size_t m = 0; m < mults.size(); m++) {
        size_t from = mults[m] > reach ? mults[m] - reach : 0, to = std::min(norm.size(), (size_t)mults[m] + reach + 1);
        if (from > done || m == 0) {
            if (m > 0) {
                out.norm.push_back(0xffff);
                out.pos.push_back(0);
                out.gap.push_back(0);
                carry = 0;
            }
        } else {
            from = done;
        }
        for (size_t i = from; i < to; i++) {
            if (is_mult(norm[i])) {
                carry = 3;      // hier darf Leerraum stehen oder fehlen: "ab" und "a b" finden beide "a · b"
                continue;
            }
            out.norm.push_back(norm[i]);
            out.pos.push_back(pos[i]);
            out.gap.push_back(gap[i] | carry);
            carry = 0;
        }
        done = to;
    }
    return true;
}

}  // namespace boarsview
