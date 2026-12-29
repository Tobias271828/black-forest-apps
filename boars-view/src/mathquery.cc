#include "mathquery.h"

#include <glib.h>

#include <algorithm>
#include <map>
#include <set>

namespace boarsview {

static const size_t MAX_VARIANTS = 32;

// ------------------------------------------------------------------ Symboltabellen
using Alts = std::vector<const char*>;

static const std::map<std::string, Alts>& latex_symbols() {
    static const std::map<std::string, Alts> t = {
        {"alpha", {"α"}}, {"beta", {"β"}}, {"gamma", {"γ"}}, {"delta", {"δ"}}, {"zeta", {"ζ"}},
        {"eta", {"η"}}, {"iota", {"ι"}}, {"lambda", {"λ"}}, {"mu", {"μ", "µ"}}, {"nu", {"ν"}}, {"xi", {"ξ"}},
        {"omicron", {"ο"}}, {"tau", {"τ"}}, {"upsilon", {"υ"}}, {"chi", {"χ"}}, {"psi", {"ψ"}},
        {"omega", {"ω"}}, {"Gamma", {"Γ"}}, {"Delta", {"Δ", "∆"}}, {"Theta", {"Θ"}}, {"Lambda", {"Λ"}},
        {"Xi", {"Ξ"}}, {"Pi", {"Π"}}, {"Sigma", {"Σ"}}, {"Upsilon", {"Υ"}}, {"Phi", {"Φ"}},
        {"Psi", {"Ψ"}}, {"Omega", {"Ω", "Ω"}},
        {"epsilon", {"ϵ", "ε"}}, {"varepsilon", {"ε", "ϵ"}}, {"theta", {"θ", "ϑ"}}, {"vartheta", {"ϑ", "θ"}},
        {"phi", {"ϕ", "φ"}}, {"varphi", {"φ", "ϕ"}}, {"rho", {"ρ", "ϱ"}}, {"varrho", {"ϱ", "ρ"}},
        {"sigma", {"σ", "ς"}}, {"varsigma", {"ς", "σ"}}, {"pi", {"π", "ϖ"}}, {"varpi", {"ϖ", "π"}},
        {"kappa", {"κ", "ϰ"}}, {"varkappa", {"ϰ", "κ"}},
        {"cdot", {"⋅", "·"}}, {"times", {"×"}}, {"div", {"÷"}}, {"pm", {"±"}}, {"mp", {"∓"}},
        {"ast", {"∗", "*"}}, {"star", {"⋆"}}, {"circ", {"◦", "∘"}}, {"bullet", {"•"}},
        {"oplus", {"⊕"}}, {"otimes", {"⊗"}}, {"ominus", {"⊖"}}, {"odot", {"⊙"}},
        {"leq", {"≤"}}, {"leqslant", {"≤"}}, {"geqslant", {"≥"}}, {"coloneqq", {":="}}, {"longmapsto", {"↦"}}, {"Longrightarrow", {"⇒"}}, {"Longleftarrow", {"⇐"}}, {"Longleftrightarrow", {"⇔"}}, {"longleftrightarrow", {"↔"}}, {"colon", {":"}}, {"bmod", {"mod"}}, {"pmod", {"mod"}}, {"le", {"≤"}}, {"geq", {"≥"}}, {"ge", {"≥"}}, {"neq", {"≠"}}, {"ne", {"≠"}},
        {"not", {"\u0338"}}, {"ll", {"≪"}}, {"gg", {"≫"}}, {"approx", {"≈"}}, {"equiv", {"≡"}},
        {"sim", {"∼", "~"}}, {"simeq", {"≃"}}, {"cong", {"≅"}}, {"propto", {"∝"}}, {"doteq", {"≐"}},
        {"prec", {"≺"}}, {"succ", {"≻"}}, {"preceq", {"⪯"}}, {"succeq", {"⪰"}}, {"perp", {"⊥"}},
        {"parallel", {"∥"}}, {"mid", {"|", "∣"}}, {"nmid", {"∤"}},
        {"infty", {"∞"}}, {"partial", {"∂"}}, {"nabla", {"∇"}},
        {"forall", {"∀"}}, {"exists", {"∃"}}, {"nexists", {"∄"}}, {"neg", {"¬"}}, {"lnot", {"¬"}},
        {"wedge", {"∧"}}, {"land", {"∧"}}, {"vee", {"∨"}}, {"lor", {"∨"}},
        {"in", {"∈"}}, {"notin", {"∉", "∈/", "/∈"}}, {"ni", {"∋"}}, {"subset", {"⊂"}}, {"subseteq", {"⊆"}},
        {"subsetneq", {"⊊"}}, {"supset", {"⊃"}}, {"supseteq", {"⊇"}}, {"cup", {"∪"}}, {"cap", {"∩"}},
        {"sqcup", {"⊔"}}, {"sqcap", {"⊓"}}, {"setminus", {"∖", "\\"}}, {"emptyset", {"∅"}},
        {"varnothing", {"∅"}}, {"angle", {"∠"}}, {"triangle", {"△"}}, {"therefore", {"∴"}},
        {"because", {"∵"}}, {"top", {"⊤"}}, {"bot", {"⊥"}}, {"vdash", {"⊢"}}, {"models", {"⊨"}},
        {"to", {"→"}}, {"rightarrow", {"→"}}, {"leftarrow", {"←"}}, {"gets", {"←"}},
        {"leftrightarrow", {"↔"}}, {"Rightarrow", {"⇒"}}, {"Leftarrow", {"⇐"}},
        {"Leftrightarrow", {"⇔"}}, {"iff", {"⇔", "⟺"}}, {"implies", {"⇒", "⟹"}}, {"mapsto", {"↦"}},
        {"uparrow", {"↑"}}, {"downarrow", {"↓"}}, {"longrightarrow", {"⟶", "−→"}},
        {"longleftarrow", {"⟵"}}, {"hookrightarrow", {"↪"}}, {"rightharpoonup", {"⇀"}},
        {"leadsto", {"⇝"}}, {"twoheadrightarrow", {"↠"}}, {"rightsquigarrow", {"⇝"}},
        {"hbar", {"ℏ", "ħ"}}, {"ell", {"ℓ"}}, {"Re", {"ℜ"}}, {"Im", {"ℑ"}}, {"aleph", {"ℵ"}}, {"wp", {"℘"}},
        {"ldots", {"…"}}, {"dots", {"…"}}, {"cdots", {"⋯", "···"}}, {"vdots", {"⋮"}}, {"ddots", {"⋱"}},
        {"prime", {"′"}}, {"dagger", {"†"}}, {"ddagger", {"‡"}}, {"S", {"§"}}, {"degree", {"°"}},
        {"langle", {"⟨"}}, {"rangle", {"⟩"}}, {"lceil", {"⌈"}}, {"rceil", {"⌉"}}, {"lfloor", {"⌊"}},
        {"rfloor", {"⌋"}}, {"lbrace", {"{"}}, {"rbrace", {"}"}}, {"lvert", {"|"}}, {"rvert", {"|"}},
        {"vert", {"|"}}, {"lVert", {"‖"}}, {"rVert", {"‖"}}, {"Vert", {"‖"}}, {"backslash", {"\\"}},
        {"square", {"□"}}, {"Box", {"□"}}, {"blacksquare", {"■"}}, {"qed", {"□"}}, {"checkmark", {"✓"}},
        {"complement", {"∁"}}, {"wr", {"≀"}}, {"rtimes", {"⋊"}}, {"ltimes", {"⋉"}}, {"bowtie", {"⋈"}},
        {"coprod", {"∐"}}, {"bigoplus", {"⨁"}}, {"bigotimes", {"⨂"}}, {"bigvee", {"⋁"}}, {"bigwedge", {"⋀"}},
    };
    return t;
}

struct BigOp { const char* sym; const char* cmex; };
static const std::map<std::string, BigOp>& big_ops() {
    // Große Operatoren setzt TeX mit CMEX: ohne ToUnicode stehen im PDF-Text dann Buchstaben
    // (P, X für ∑ ...). Sie werden zusätzlich über die Schriftart erkannt.
    static const std::map<std::string, BigOp> t = {
        {"sum", {"∑", "PX"}}, {"prod", {"∏", "QY"}}, {"int", {"∫", "RZ"}}, {"oint", {"∮", "HI"}},
        {"iint", {"∬", "RZ"}}, {"iiint", {"∭", "RZ"}}, {"bigcup", {"⋃", "S["}}, {"bigcap", {"⋂", "T\\"}},
    };
    return t;
}

static const std::set<std::string> kFuncs = {
    "sin", "cos", "tan", "cot", "sec", "csc", "arcsin", "arccos", "arctan", "sinh", "cosh", "tanh",
    "coth", "log", "ln", "lg", "exp", "min", "max", "sup", "inf", "lim", "limsup", "liminf", "det",
    "dim", "ker", "deg", "gcd", "arg", "Pr", "hom", "mod", "sgn", "tr", "id", "im", "lcm"};

static const std::set<std::string> kPass = {
    "mathrm", "mathbf", "mathit", "mathsf", "mathtt", "mathnormal", "boldsymbol", "bm", "text",
    "textrm", "textbf", "textit", "textsf", "texttt", "operatorname", "mbox", "hbox", "vec", "hat",
    "bar", "tilde", "dot", "ddot", "dddot", "overline", "underline", "overrightarrow", "mathring", "widehat",
    "widetilde", "emph", "mathop", "mathrel", "mathbin", "pmb", "check", "breve", "acute", "grave"};

static const std::set<std::string> kSize = {
    "big", "Big", "bigg", "Bigg", "bigl", "bigr", "Bigl", "Bigr", "biggl", "biggr", "Biggl", "Biggr",
    "left", "right", "middle", "displaystyle", "textstyle", "scriptstyle", "limits", "nolimits"};

static const std::set<std::string> kSpace = {"quad", "qquad", "enspace", "thinspace", "space", "hspace"};

static std::u32string U(const char* s) { return to_u32(s); }

char32_t styled_char(const std::string& style, char32_t c) {
    bool up = c >= 'A' && c <= 'Z', lo = c >= 'a' && c <= 'z';
    if (style == "bb") {
        switch (c) {
            case 'C': return 0x2102; case 'H': return 0x210d; case 'N': return 0x2115;
            case 'P': return 0x2119; case 'Q': return 0x211a; case 'R': return 0x211d;
            case 'Z': return 0x2124;
        }
        if (up) return 0x1d538 + (c - 'A');
        if (lo) return 0x1d552 + (c - 'a');
        if (c >= '0' && c <= '9') return 0x1d7d8 + (c - '0');
    } else if (style == "cal") {
        switch (c) {
            case 'B': return 0x212c; case 'E': return 0x2130; case 'F': return 0x2131;
            case 'H': return 0x210b; case 'I': return 0x2110; case 'L': return 0x2112;
            case 'M': return 0x2133; case 'R': return 0x211b; case 'e': return 0x212f;
            case 'g': return 0x210a; case 'o': return 0x2134;
        }
        if (up) return 0x1d49c + (c - 'A');
        if (lo) return 0x1d4b6 + (c - 'a');
    } else if (style == "frak") {
        switch (c) {
            case 'C': return 0x212d; case 'H': return 0x210c; case 'I': return 0x2111;
            case 'R': return 0x211c; case 'Z': return 0x2128;
        }
        if (up) return 0x1d504 + (c - 'A');
        if (lo) return 0x1d51e + (c - 'a');
    }
    return c;
}

// ------------------------------------------------------------------ Knoten bauen
static MNode sym(std::u32string s, bool upright = false) {
    MNode n;
    n.k = MNode::Sym;
    n.alts.push_back(std::move(s));
    n.upright = upright;
    return n;
}

// \dot{x}, hat(a): auf der Seite steht dafür ein zusammengesetztes Zeichen (ẋ, â).
static void add_accent(MNode& arg, const std::string& name) {
    static const std::map<std::string, char32_t> marks = {
        {"hat", 0x302}, {"widehat", 0x302}, {"tilde", 0x303}, {"widetilde", 0x303}, {"bar", 0x304},
        {"macron", 0x304}, {"dot", 0x307}, {"ddot", 0x308}, {"dot.double", 0x308}, {"mathring", 0x30a},
        {"check", 0x30c}, {"caron", 0x30c}, {"breve", 0x306}, {"acute", 0x301}, {"grave", 0x300},
        {"vec", 0x20d7}, {"arrow", 0x20d7}, {"dot.triple", 0x20db}, {"dddot", 0x20db}};
    auto it = marks.find(name);
    MNode* n = &arg;
    while (n->k == MNode::Row && n->kids.size() == 1) n = &n->kids[0];
    if (it == marks.end() || n->k != MNode::Sym) return;
    // Wie im Index: das zusammengesetzte Zeichen, wenn es eines gibt, sonst Buchstabe + Akzent.
    for (auto& alt : n->alts) {
        gunichar comp;
        if (alt.size() != 1) continue;
        if (g_unichar_compose((gunichar)alt[0], (gunichar)it->second, &comp)) alt = std::u32string(1, (char32_t)comp);
        else alt.push_back(it->second);
    }
}

static MNode sym_alts(const Alts& a) {
    MNode n;
    n.k = MNode::Sym;
    for (auto s : a) n.alts.push_back(U(s));
    return n;
}

static MNode space(bool hard) {
    MNode n;
    n.k = MNode::Space;
    n.alts.push_back(U" ");
    if (hard) n.name = "hard";
    return n;
}

static MNode row(std::vector<MNode> kids, const std::string& name = "") {
    MNode n;
    n.k = MNode::Row;
    n.kids = std::move(kids);
    n.name = name;
    return n;
}

static MNode unary(MNode::Kind k, MNode arg, const std::string& name = "") {
    MNode n;
    n.k = k;
    n.name = name;
    n.kids.push_back(std::move(arg));
    return n;
}

static MNode word(const std::u32string& w, bool upright) {
    std::vector<MNode> kids;
    for (char32_t c : w) kids.push_back(sym(std::u32string(1, c), upright));
    return kids.size() == 1 ? kids[0] : row(std::move(kids));
}

static MNode big(const std::string& name) {
    const BigOp& b = big_ops().at(name);
    MNode n;
    n.k = MNode::Big;
    n.name = name;
    n.alts.push_back(U(b.sym));
    n.font_chars = U(b.cmex);
    return n;
}

static MNode plain_char(char32_t c) {
    if (c == '-') { MNode n = sym(U"−"); n.alts.push_back(U"-"); return n; }
    if (c == '\'') { MNode n = sym(U"′"); n.alts.push_back(U"'"); return n; }
    if (c == ' ' || c == '\t' || c == '\n') return space(false);
    return sym(std::u32string(1, c), c < 'A' || (c > 'Z' && c < 'a') || c > 'z');
}

// ------------------------------------------------------------------ LaTeX
struct LatexParser {
    std::u32string s;
    size_t i = 0;

    std::vector<MNode> parse(bool until_brace) {
        std::vector<MNode> items;
        while (i < s.size()) {
            if (s[i] == '}' ) {
                i++;
                if (until_brace) return items;
                continue;
            }
            token(items);
        }
        return items;
    }

    void skip_spaces() { while (i < s.size() && s[i] == ' ') i++; }

    MNode arg() {       // {Gruppe}, einzelnes Zeichen oder Befehl
        skip_spaces();
        if (i >= s.size()) return row({});
        if (s[i] == '{') {
            i++;
            return row(parse(true));
        }
        std::vector<MNode> one;
        token(one);
        return row(std::move(one));
    }

    void token(std::vector<MNode>& out) {
        char32_t c = s[i];
        if (c == '\\') { command(out); return; }
        i++;
        if (c == '{') { out.push_back(row(parse(true))); return; }
        if (c == '^') { out.push_back(unary(MNode::Sup, arg())); return; }
        if (c == '_') { out.push_back(unary(MNode::Sub, arg())); return; }
        if (c == '$' || c == '&') return;
        if (c == '~') { out.push_back(space(true)); return; }
        out.push_back(plain_char(c));
    }

    void command(std::vector<MNode>& out) {
        i++;    // Backslash
        if (i >= s.size()) { out.push_back(sym(U"\\")); return; }
        char32_t c = s[i];
        if (!g_ascii_isalpha((char)(c < 128 ? c : 0))) {    // \{  \,  \\  \|
            i++;
            if (c == ',' || c == ';' || c == ':' || c == '!' || c == ' ' || c == '\\') out.push_back(space(true));
            else if (c == '|') out.push_back(sym(U"‖"));
            else out.push_back(sym(std::u32string(1, c)));
            return;
        }
        std::string name;
        while (i < s.size() && s[i] < 128 && g_ascii_isalpha((char)s[i])) name.push_back((char)s[i++]);
        if (name == "sqrt") {
            MNode n;
            n.k = MNode::Sqrt;
            MNode index = row({});
            if (i < s.size() && s[i] == '[') {
                size_t end = s.find(U']', i);
                LatexParser sub{s.substr(i + 1, end == std::u32string::npos ? end : end - i - 1)};
                index = row(sub.parse(false));
                i = end == std::u32string::npos ? s.size() : end + 1;
            }
            n.kids.push_back(arg());
            if (!index.kids.empty()) n.kids.push_back(index);
            out.push_back(std::move(n));
            return;
        }
        if (big_ops().count(name)) { out.push_back(big(name)); return; }
        auto it = latex_symbols().find(name);
        if (it != latex_symbols().end()) { out.push_back(sym_alts(it->second)); return; }
        if (kFuncs.count(name)) { out.push_back(word(to_u32(name), true)); return; }
        if (kPass.count(name)) {
            bool text = name.rfind("text", 0) == 0 || name == "mathrm" || name == "operatorname" || name == "mbox";
            MNode a = arg();
            if (text)
                for (auto& k : a.kids) k.upright = true;
            add_accent(a, name);
            out.push_back(unary(MNode::Styled, std::move(a), "pass"));
            return;
        }
        if (kSpace.count(name)) {
            if (name == "hspace") arg();
            out.push_back(space(true));
            return;
        }
        if (kSize.count(name)) {
            if (name == "left" || name == "right" || name == "middle") {
                skip_spaces();
                if (i < s.size() && s[i] == '.') i++;       // unsichtbarer Begrenzer
            }
            return;
        }
        if (name == "mathbb" || name == "Bbb" || name == "mathds") { out.push_back(unary(MNode::Styled, arg(), "bb")); return; }
        if (name == "mathcal" || name == "mathscr") { out.push_back(unary(MNode::Styled, arg(), "cal")); return; }
        if (name == "mathfrak") { out.push_back(unary(MNode::Styled, arg(), "frak")); return; }
        if (name == "frac" || name == "dfrac" || name == "tfrac" || name == "binom" || name == "tbinom" || name == "dbinom") {
            MNode n;
            n.k = MNode::Frac;
            if (name.find("binom") != std::string::npos) n.name = "binom";
            n.kids.push_back(arg());
            n.kids.push_back(arg());
            out.push_back(std::move(n));
            return;
        }
        if (name == "begin" || name == "end") { arg(); return; }
        out.push_back(word(to_u32("\\" + name), true));     // unbekannt: wörtlich
    }
};

// ------------------------------------------------------------------ Typst
static const std::map<std::string, Alts>& typst_symbols() {
    static const std::map<std::string, Alts> t = {
        {"oo", {"∞"}}, {"infinity", {"∞"}}, {"union", {"∪"}}, {"sect", {"∩"}}, {"inter", {"∩"}},
        {"in.not", {"∉", "∈/", "/∈"}}, {"in.rev", {"∋"}}, {"subset.eq", {"⊆"}}, {"subset.neq", {"⊊"}},
        {"supset.eq", {"⊇"}}, {"not", {"¬"}}, {"and", {"∧"}}, {"or", {"∨"}}, {"dot", {"⋅", "·"}},
        {"dot.op", {"⋅", "·"}}, {"dot.c", {"·", "⋅"}}, {"circle.small", {"◦", "∘"}}, {"compose", {"◦", "∘"}},
        {"plus", {"+"}}, {"minus", {"−", "-"}}, {"plus.minus", {"±"}}, {"minus.plus", {"∓"}},
        {"plus.circle", {"⊕"}}, {"xor", {"⊕"}}, {"times.circle", {"⊗"}}, {"dot.circle", {"⊙"}},
        {"eq", {"="}}, {"lt", {"<"}}, {"gt", {">"}}, {"lt.eq", {"≤"}}, {"gt.eq", {"≥"}},
        {"eq.not", {"≠"}}, {"tilde", {"∼", "~"}}, {"tilde.op", {"∼", "~"}}, {"tilde.eq", {"≃"}},
        {"tilde.equiv", {"≅"}}, {"prop", {"∝"}}, {"lt.double", {"≪"}}, {"gt.double", {"≫"}},
        {"prec.eq", {"⪯"}}, {"succ.eq", {"⪰"}}, {"divides", {"|", "∣"}}, {"divides.not", {"∤"}},
        {"diff", {"∂"}}, {"gradient", {"∇"}}, {"nothing", {"∅"}}, {"without", {"∖", "\\"}},
        {"tack.r", {"⊢"}}, {"tack.l", {"⊣"}}, {"tack.r.double", {"⊨"}},
        {"arrow", {"→"}}, {"arrow.r", {"→"}}, {"arrow.l", {"←"}}, {"arrow.l.r", {"↔"}},
        {"arrow.r.double", {"⇒"}}, {"arrow.l.double", {"⇐"}}, {"arrow.l.r.double", {"⇔"}},
        {"arrow.r.bar", {"↦"}}, {"arrow.t", {"↑"}}, {"arrow.b", {"↓"}}, {"arrow.r.long", {"⟶", "−→"}},
        {"arrow.l.long", {"⟵"}}, {"arrow.r.double.long", {"⟹", "⇒"}}, {"arrow.l.r.double.long", {"⟺", "⇔"}},
        {"arrow.r.hook", {"↪"}}, {"arrow.r.squiggly", {"⇝"}}, {"arrow.r.twohead", {"↠"}},
        {"harpoon.rt", {"⇀"}}, {"planck", {"ℏ", "ħ"}}, {"planck.reduce", {"ℏ", "ħ"}}, {"alef", {"ℵ"}},
        {"dots", {"…"}}, {"dots.h", {"…"}}, {"dots.c", {"⋯", "···"}}, {"dots.h.c", {"⋯", "···"}},
        {"dots.v", {"⋮"}}, {"dots.down", {"⋱"}}, {"angle.l", {"⟨"}}, {"angle.r", {"⟩"}},
        {"chevron.l", {"⟨"}}, {"chevron.r", {"⟩"}}, {"bar.v", {"|"}}, {"bar.v.double", {"‖"}},
        {"bar", {"|"}}, {"dagger.double", {"‡"}}, {"section", {"§"}}, {"square", {"□"}},
        {"qed", {"□"}}, {"product.co", {"∐"}}, {"join", {"⋈"}}, {"emptyset", {"∅"}},
        {"epsilon", {"ε", "ϵ"}}, {"epsilon.alt", {"ϵ", "ε"}}, {"phi", {"φ", "ϕ"}}, {"phi.alt", {"ϕ", "φ"}},
        {"theta.alt", {"ϑ", "θ"}}, {"pi.alt", {"ϖ", "π"}}, {"rho.alt", {"ϱ", "ρ"}},
        {"sigma.alt", {"ς", "σ"}}, {"kappa.alt", {"ϰ", "κ"}}, {"backslash", {"\\"}},
        {"brace.l", {"{"}}, {"brace.r", {"}"}}, {"paren.l", {"("}}, {"paren.r", {")"}},
        {"bracket.l", {"["}}, {"bracket.r", {"]"}}, {"floor.l", {"⌊"}}, {"floor.r", {"⌋"}},
        {"ceil.l", {"⌈"}}, {"ceil.r", {"⌉"}}, {"hyph", {"-"}}, {"colon", {":"}}, {"comma", {","}},
        {"amp", {"&"}}, {"percent", {"%"}}, {"hash", {"#"}}, {"dollar", {"$"}}, {"slash", {"/"}},
    };
    return t;
}

static const std::map<std::string, const char*> kTypstBig = {
    {"sum", "sum"}, {"product", "prod"}, {"integral", "int"}, {"integral.cont", "oint"},
    {"integral.double", "iint"}, {"integral.triple", "iiint"}, {"union.big", "bigcup"},
    {"sect.big", "bigcap"}, {"inter.big", "bigcap"}};

static const std::set<std::string> kTypstSpace = {"quad", "wide", "thin", "med", "thick", "space"};
static const std::set<std::string> kTypstPass = {
    "bold", "italic", "upright", "sans", "mono", "serif", "op", "text", "hat", "tilde", "dot", "macron",
    "dot.double", "dot.triple",
    "arrow", "vec", "overline", "underline", "cancel", "lr", "display", "inline", "script", "sscript",
    "accent", "mat", "cases", "grave", "acute", "breve", "caron", "circle", "overbrace", "underbrace",
    "mid", "limits", "scripts"};

struct TypstParser {
    std::u32string s;
    size_t i = 0;

    bool at(const char* lit) const {
        size_t n = strlen(lit);
        if (i + n > s.size()) return false;
        for (size_t k = 0; k < n; k++)
            if (s[i + k] != (char32_t)(unsigned char)lit[k]) return false;
        return true;
    }

    static bool alpha(char32_t c) { return c < 128 && g_ascii_isalpha((char)c); }
    static bool digit(char32_t c) { return c >= '0' && c <= '9'; }
    bool plain_slash = false;       // a/b wörtlich statt als Bruch
    bool saw_slash = false;

    // Liest bis zu einem der Endzeichen (auf oberster Ebene); das Endzeichen bleibt stehen.
    std::vector<MNode> parse(const char* stops) {
        std::vector<MNode> out;
        while (i < s.size()) {
            char32_t c = s[i];
            if (c < 128 && strchr(stops, (char)c) && c) return out;
            if (c == '^' || c == '_') {
                i++;
                out.push_back(unary(c == '^' ? MNode::Sup : MNode::Sub, strip(script_arg())));
                continue;
            }
            if (c == '/') saw_slash = true;
            if (c == '/' && !plain_slash) {
                i++;
                // Zähler: das letzte Teil samt seiner Hoch-/Tiefstellungen
                std::vector<MNode> num;
                while (!out.empty() && (out.back().k == MNode::Sup || out.back().k == MNode::Sub || out.back().k == MNode::Space)) {
                    if (out.back().k != MNode::Space) num.insert(num.begin(), out.back());
                    out.pop_back();
                }
                if (!out.empty()) {
                    num.insert(num.begin(), out.back());
                    out.pop_back();
                }
                while (i < s.size() && s[i] == ' ') i++;
                std::vector<MNode> den;
                atom(den);
                MNode f;
                f.k = MNode::Frac;
                f.kids.push_back(num.size() == 1 ? strip(num[0]) : row(std::move(num)));
                f.kids.push_back(den.size() == 1 ? strip(den[0]) : row(std::move(den)));
                out.push_back(std::move(f));
                continue;
            }
            atom(out);
        }
        return out;
    }

    static MNode strip(MNode n) {       // (a+b) als Argument: Klammern fallen weg
        if (n.k == MNode::Row && n.name == "paren" && n.kids.size() >= 2) {
            n.kids.erase(n.kids.begin());
            n.kids.pop_back();
            n.name.clear();
        }
        return n.k == MNode::Row ? n : row({n});
    }

    MNode script_arg() {
        std::vector<MNode> one;
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) {     // x^-1
            atom(one);
        }
        atom(one);
        return one.size() == 1 ? one[0] : row(std::move(one));
    }

    MNode group(char32_t open, char32_t close, bool keep) {
        i++;    // öffnende Klammer
        char stops[2] = {(char)close, 0};
        std::vector<MNode> inner = parse(stops);
        if (i < s.size()) i++;
        if (!keep) return row(std::move(inner));
        inner.insert(inner.begin(), sym(std::u32string(1, open), true));
        inner.push_back(sym(std::u32string(1, close), true));
        return row(std::move(inner), "paren");
    }

    std::vector<MNode> call_args() {    // nach dem Funktionsnamen: (a, b, ...)
        std::vector<MNode> args;
        i++;
        while (i < s.size()) {
            args.push_back(row(parse(",;)")));
            if (i >= s.size()) break;
            char32_t c = s[i++];
            if (c == ')') break;
        }
        return args;
    }

    void atom(std::vector<MNode>& out) {
        if (i >= s.size()) return;
        char32_t c = s[i];
        static const struct { const char* lit; Alts alts; } shorthands[] = {
            {"<=>", {"⇔"}}, {"<->", {"↔"}}, {"|->", {"↦"}}, {"-->", {"⟶", "−→"}}, {"==>", {"⟹", "⇒"}},
            {"...", {"…"}}, {"->", {"→"}}, {"<-", {"←"}}, {"=>", {"⇒"}}, {"<=", {"≤"}}, {">=", {"≥"}},
            {"!=", {"≠"}}, {":=", {":=", "≔"}}, {"<<", {"≪"}}, {">>", {"≫"}}, {"||", {"‖"}},
            {"~~", {"≈"}}, {"[|", {"⟦"}}, {"|]", {"⟧"}}, {"*", {"∗", "*"}}, {"~", {"∼", "~"}},
        };
        for (auto& sh : shorthands)
            if (at(sh.lit)) {
                i += strlen(sh.lit);
                out.push_back(sym_alts(sh.alts));
                return;
            }
        if (c == '(') { out.push_back(group('(', ')', true)); return; }
        if (c == '{') { out.push_back(group('{', '}', false)); return; }   // LaTeX-Gewohnheit: x^{2}
        if (c == '"') {
            size_t end = s.find(U'"', i + 1);
            std::u32string t = s.substr(i + 1, end == std::u32string::npos ? end : end - i - 1);
            i = end == std::u32string::npos ? s.size() : end + 1;
            out.push_back(word(t, true));
            return;
        }
        if (c == '$' || c == '&' || c == '#') { i++; return; }
        if (c == '\\') {
            i++;
            if (i < s.size() && !alpha(s[i]) && s[i] != ' ') out.push_back(sym(std::u32string(1, s[i++])));
            return;
        }
        if (digit(c)) {
            std::u32string num;
            while (i < s.size() && (digit(s[i]) || (s[i] == '.' && i + 1 < s.size() && digit(s[i + 1])))) num.push_back(s[i++]);
            out.push_back(word(num, true));
            return;
        }
        if (alpha(c)) { ident(out); return; }
        i++;
        out.push_back(plain_char(c));
    }

    void ident(std::vector<MNode>& out) {
        std::string base;
        while (i < s.size() && alpha(s[i])) base.push_back((char)s[i++]);
        size_t after_base = i;
        std::string full = base;
        while (i + 1 < s.size() && s[i] == '.' && (alpha(s[i + 1]) || digit(s[i + 1]))) {
            full.push_back('.');
            i++;
            while (i < s.size() && (alpha(s[i]) || digit(s[i]))) full.push_back((char)s[i++]);
        }
        // Akzent mit Zusatz als Funktion: dot.double(y)
        if (full != base && i < s.size() && s[i] == '(' && kTypstPass.count(full)) {
            base = full;
            after_base = i;
        }
        if (base.size() == 1) {         // einzelner Buchstabe: Variable
            i = after_base;
            out.push_back(sym(std::u32string(1, (char32_t)base[0])));
            return;
        }
        // Symbol mit Zusätzen: den längsten bekannten Namen nehmen (arrow.r.double -> arrow.r -> arrow)
        std::string name = full;
        bool pass_call = after_base < s.size() && s[after_base] == '(' && full == base && kTypstPass.count(base);
        while (!pass_call) {
            if (kTypstBig.count(name)) { out.push_back(big(kTypstBig.at(name))); return; }
            if (big_ops().count(name)) { out.push_back(big(name.c_str())); return; }
            auto it = typst_symbols().find(name);
            if (it != typst_symbols().end()) { out.push_back(sym_alts(it->second)); return; }
            auto il = latex_symbols().find(name);
            if (il != latex_symbols().end()) { out.push_back(sym_alts(il->second)); return; }
            size_t dot = name.rfind('.');
            if (dot == std::string::npos) break;
            name.resize(dot);
        }
        i = after_base;
        if (base.size() == 2 && base[0] == base[1] && g_ascii_isupper(base[0])) {    // RR, NN, ZZ
            out.push_back(unary(MNode::Styled, row({sym(std::u32string(1, (char32_t)base[0]))}), "bb"));
            return;
        }
        if (kTypstSpace.count(base)) { out.push_back(space(true)); return; }
        if (kFuncs.count(base)) { out.push_back(word(to_u32(base), true)); return; }
        bool call = i < s.size() && s[i] == '(';
        if (call) {
            auto wrap = [&](const char32_t* l, const char32_t* r) {
                auto args = call_args();
                std::vector<MNode> kids;
                kids.push_back(sym(l, true));
                for (auto& a : args) kids.push_back(a);
                kids.push_back(sym(r, true));
                out.push_back(row(std::move(kids)));
            };
            if (base == "sqrt" || base == "root") {
                auto args = call_args();
                MNode n;
                n.k = MNode::Sqrt;
                if (base == "root" && args.size() >= 2) {
                    n.kids.push_back(args[1]);
                    n.kids.push_back(args[0]);
                } else {
                    n.kids.push_back(args.empty() ? row({}) : args[0]);
                }
                out.push_back(std::move(n));
                return;
            }
            if (base == "frac" || base == "binom") {
                auto args = call_args();
                args.resize(2, row({}));
                MNode n;
                n.k = MNode::Frac;
                if (base == "binom") n.name = "binom";
                n.kids = {args[0], args[1]};
                out.push_back(std::move(n));
                return;
            }
            if (base == "bb" || base == "cal" || base == "frak") {
                auto args = call_args();
                out.push_back(unary(MNode::Styled, args.empty() ? row({}) : args[0], base));
                return;
            }
            if (base == "abs") { wrap(U"|", U"|"); return; }
            if (base == "norm") { wrap(U"‖", U"‖"); return; }
            if (base == "floor") { wrap(U"⌊", U"⌋"); return; }
            if (base == "ceil") { wrap(U"⌈", U"⌉"); return; }
            if (base == "round") { wrap(U"⌊", U"⌉"); return; }
            if (kTypstPass.count(base)) {
                auto args = call_args();
                std::vector<MNode> kids;
                for (auto& a : args) {
                    if (base == "text" || base == "op" || base == "upright")
                        for (auto& k : a.kids) k.upright = true;
                    add_accent(a, base);
                    kids.push_back(a);
                }
                out.push_back(unary(MNode::Styled, row(std::move(kids)), "pass"));
                return;
            }
        }
        out.push_back(word(to_u32(base), true));       // unbekanntes Wort: wörtlich
    }
};

// ------------------------------------------------------------------ Baum -> Zeichenfolgen
struct RawVar {
    std::u32string s;
    std::vector<int8_t> lv;
    bool loose = false;     // ein Malzeichen wurde weggelassen: nur als freistehende Zeichenfolge suchen
    bool by_place = false;  // enthält einen Wurzelindex: als Zeichenfolge nicht von "3√x" (3 mal Wurzel) zu
                            // unterscheiden, nur über die Lage (Atome)
    bool operator==(const RawVar& o) const { return s == o.s && lv == o.lv; }
};

static void push_unique(std::vector<RawVar>& v, RawVar x) {
    if (v.size() < MAX_VARIANTS && std::find(v.begin(), v.end(), x) == v.end()) v.push_back(std::move(x));
}

static const char32_t* kSupFrom = U"0123456789+-=()ni−";
static const char32_t* kSupTo = U"⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻⁼⁽⁾ⁿⁱ⁻";
static const char32_t* kSubFrom = U"0123456789+-=()aehijklmnoprstuvx−";
static const char32_t* kSubTo = U"₀₁₂₃₄₅₆₇₈₉₊₋₌₍₎ₐₑₕᵢⱼₖₗₘₙₒₚᵣₛₜᵤᵥₓ₋";

static bool map_script(const std::u32string& in, const char32_t* from, const char32_t* to, std::u32string& out) {
    std::u32string f(from), t(to);
    out.clear();
    for (char32_t c : in) {
        if (c == ' ') continue;
        size_t p = f.find(c);
        if (p == std::u32string::npos) return false;
        out.push_back(t[p]);
    }
    return !out.empty();
}

static std::vector<RawVar> flatten(const MNode& n, int lv);

// Dieselbe Formel wird verschieden geschrieben: der Malpunkt als ⋅, * oder × – oder gar nicht;
// Auslassungspunkte auf der Grundlinie oder mittig. Solche Zeichen bekommen alle Schreibweisen.
static bool mult_sign(const MNode& n) {
    if (n.k != MNode::Sym || n.alts.empty()) return false;
    std::u32string a;
    std::vector<uint8_t> gp;
    normalize_query(n.alts[0], nullptr, a, gp, nullptr);
    return a == U"\u00b7" || a == U"*";
}

static void relax(std::vector<MNode>& kids) {
    auto digit_at = [&](size_t k, bool last) {
        const MNode& m = kids[k];
        if (m.k != MNode::Sym || m.alts.empty() || m.alts[0].empty()) return false;
        char32_t c = last ? m.alts[0].back() : m.alts[0].front();
        return c >= '0' && c <= '9';
    };
    for (size_t i = 0; i < kids.size(); i++) {
        MNode& n = kids[i];
        relax(n.kids);
        if (n.k != MNode::Sym || n.alts.empty()) continue;
        std::u32string a;
        std::vector<uint8_t> gp;
        normalize_query(n.alts[0], nullptr, a, gp, nullptr);
        if (n.alts[0] == U"\u0338" && i + 1 < kids.size()) {      // \not\in: wie \notin auch als "/∈" gesetzt
            size_t k = i + 1;
            while (k + 1 < kids.size() && kids[k].k == MNode::Space) k++;
            if (kids[k].k == MNode::Sym && !kids[k].alts.empty() && kids[k].alts[0] == U"∈") {
                kids[k].alts = {U"∉", U"∈/", U"/∈"};
                kids.erase(kids.begin() + (std::ptrdiff_t)i, kids.begin() + (std::ptrdiff_t)k);
                i--;
                continue;
            }
        }
        if (mult_sign(n)) {
            // Weggelassen wird ein Malzeichen nur zwischen zwei Faktoren – nicht der Stern in K^*
            // (dort gilt nur * oder ×) und nicht zwischen Ziffern (2·3 ist nicht 23).
            auto factor = [&](long k, int step) -> long {
                while (k >= 0 && k < (long)kids.size() && kids[k].k == MNode::Space && kids[k].name != "hard") k += step;
                return k >= 0 && k < (long)kids.size() && kids[k].k != MNode::Space && !mult_sign(kids[k]) ? k : -1;
            };
            long l = factor((long)i - 1, -1), r = factor((long)i + 1, 1);
            n.mult = true;
            if (l < 0 || r < 0) {
                n.alts = {n.alts[0], U"*", U"×"};
                continue;
            }
            n.alts = {n.alts[0], U"⋅", U"*", U"×"};
            if (!(digit_at((size_t)l, true) && digit_at((size_t)r, false))) n.alts.push_back(U"");
        } else if (a == U"×") {
            n.alts = {U"×", U"⋅", U"*"};
            n.mult = true;
        }
        else if (a == U"→") n.alts.push_back(U"-→");        // so setzt TeX \longrightarrow: Strich + Pfeil
        else if (a == U"←") n.alts.push_back(U"←-");
        else if (a == U"⇒") n.alts.push_back(U"=⇒");
        else if (a == U"⇐") n.alts.push_back(U"⇐=");
        else if (a == U"..." || a == U"⋯" || a == U"\u00b7\u00b7\u00b7") n.alts = {n.alts[0], U"…", U"⋯", U"···"};
    }
}

// Eine Formel schreibt ihre Malzeichen und Hochzahlen meist einheitlich. Statt aller Mischungen
// (deren Zahl die Obergrenze schnell sprengt) werden zuerst die einheitlichen Fassungen gebildet:
// mult = Nummer der Schreibweise für alle Malzeichen, script = 1: ²-Zeichen, 0: höhergestellte
// normale Zeichen. -1: jeweils alle.
static thread_local int g_mult = -1, g_script = -1;

static std::vector<RawVar> flatten_seq(const std::vector<MNode>& kids, int lv) {
    std::vector<RawVar> acc = {RawVar{}};
    for (auto& k : kids) {
        std::vector<RawVar> kv = flatten(k, lv);
        if (kv.empty()) continue;
        std::vector<RawVar> next;
        for (auto& a : acc) {
            for (auto& b : kv) {
                if (next.size() >= MAX_VARIANTS) break;
                RawVar x = a;
                x.s += b.s;
                x.lv.insert(x.lv.end(), b.lv.begin(), b.lv.end());
                x.loose = x.loose || b.loose;
                x.by_place = x.by_place || b.by_place;
                next.push_back(std::move(x));
            }
        }
        acc = std::move(next);
    }
    return acc;
}

static std::vector<RawVar> flatten(const MNode& n, int lv) {
    std::vector<RawVar> out;
    auto shift = [&](int d) { return lv == LV_ANY ? (int)LV_ANY : lv + d; };
    switch (n.k) {
        case MNode::Sym:
        case MNode::Big:
        case MNode::Space:
            for (size_t ai = 0; ai < n.alts.size(); ai++) {
                auto& a = n.alts[ai];
                if (n.mult && g_mult >= 0 && ai != std::min((size_t)g_mult, n.alts.size() - 1)) continue;
                // "−" und "-", "ϵ" und "ε" … sind nach der Normalisierung dasselbe: nur einmal,
                // sonst ist die Obergrenze der Varianten mit Dubletten gefüllt
                std::u32string na, nb;
                std::vector<uint8_t> gp;
                normalize_query(a, nullptr, na, gp, nullptr);
                bool dup = false;
                for (auto& o : out) {
                    normalize_query(o.s, nullptr, nb, gp, nullptr);
                    dup = dup || na == nb;
                }
                if (!dup) push_unique(out, RawVar{a, std::vector<int8_t>(a.size(), (int8_t)lv), a.empty()});
            }
            break;
        case MNode::Row:
            out = flatten_seq(n.kids, lv);
            break;
        case MNode::Sup:
        case MNode::Sub: {
            bool sup = n.k == MNode::Sup;
            for (auto& a : flatten_seq(n.kids, shift(sup ? 1 : -1))) {
                std::u32string mapped;      // echte Hoch-/Tiefzeichen (²) oder normale Zeichen, höher gesetzt
                bool can = g_script != 0 && map_script(a.s, sup ? kSupFrom : kSubFrom, sup ? kSupTo : kSubTo, mapped);
                if (can) push_unique(out, RawVar{mapped, std::vector<int8_t>(mapped.size(), (int8_t)lv)});
                if (!can || g_script < 0) push_unique(out, a);
            }
            break;
        }
        case MNode::Frac: {
            // Nur "a/b" in einer Zeile; Zähler über Nenner findet die Lagesuche (Atome).
            if (n.name == "binom") break;
            auto A = flatten(n.kids[0], LV_ANY), B = flatten(n.kids[1], LV_ANY);
            for (auto& a : A)
                for (auto& b : B) {
                    RawVar x = a;
                    x.s.push_back('/');
                    x.lv.push_back(LV_ANY);
                    x.s += b.s;
                    x.lv.insert(x.lv.end(), b.lv.begin(), b.lv.end());
                    x.loose = x.loose || b.loose;
                    x.by_place = x.by_place || b.by_place;
                    push_unique(out, std::move(x));
                }
            break;
        }
        case MNode::Sqrt: {
            // Der Wurzelindex steht im Zeichenstrom vor dem Wurzelzeichen: "3√x"
            std::vector<RawVar> idx = {RawVar{}};
            if (n.kids.size() > 1) {
                idx = flatten(n.kids[1], LV_ANY);
                for (auto& i : idx) std::fill(i.lv.begin(), i.lv.end(), (int8_t)LV_ANY);
            }
            for (auto& i : idx)
                for (auto& a : flatten(n.kids[0], lv)) {
                    RawVar x = i;
                    x.by_place = a.by_place || n.kids.size() > 1;
                    x.s.push_back(U'√');
                    x.lv.push_back((int8_t)lv);
                    x.s += a.s;
                    x.lv.insert(x.lv.end(), a.lv.begin(), a.lv.end());
                    push_unique(out, std::move(x));
                }
            break;
        }
        case MNode::Styled:
            for (auto a : flatten(n.kids[0], lv)) {
                if (n.name != "pass")
                    for (auto& c : a.s) c = styled_char(n.name, c);
                push_unique(out, std::move(a));
            }
            break;
    }
    return out;
}

static std::vector<Variant> normalized(const std::vector<RawVar>& raw, bool levels) {
    std::vector<Variant> out;
    for (auto& r : raw) {
        Variant v;
        std::vector<uint8_t> gaps;
        normalize_query(r.s, &r.lv, v.s, gaps, &v.lv);
        if (v.s.empty() || r.by_place) continue;
        v.whole = r.loose;
        if (!levels) v.lv.clear();
        else if (std::all_of(v.lv.begin(), v.lv.end(), [&](int8_t l) { return l == v.lv[0] || l == LV_ANY; })) v.lv.clear();
        bool dup = false;
        for (auto& o : out) dup = dup || (o.s == v.s && o.lv == v.lv);
        if (!dup) out.push_back(std::move(v));
    }
    return out;
}

// ------------------------------------------------------------------ Baum -> Atome
static bool only_plain(const std::vector<MNode>& kids) {
    for (auto& k : kids) {
        if (k.k == MNode::Sym || k.k == MNode::Space) continue;
        if ((k.k == MNode::Row || (k.k == MNode::Styled && k.name == "pass")) &&
            only_plain(k.k == MNode::Row ? k.kids : k.kids[0].kids))
            continue;
        return false;
    }
    return true;
}

static bool short_word(const std::u32string& s) {
    if (s.empty() || s.size() > 3) return false;
    for (char32_t c : s)
        if (!(c < 128 && g_ascii_isalnum((char)c))) return false;
    return true;
}

static void make_atom(const std::vector<MNode>& run, int lv, bool whole_ok, std::vector<Atom>& out) {
    Atom a;
    a.alts = normalized(flatten_seq(run, 0), false);
    if (a.alts.empty()) return;
    a.whole = whole_ok && std::all_of(a.alts.begin(), a.alts.end(), [](const Variant& v) { return short_word(v.s); });
    a.lv = (int8_t)lv;
    a.nodes = run;
    out.push_back(std::move(a));
}

static void collect_atoms(const std::vector<MNode>& kids, int lv, std::vector<Atom>& out) {
    std::vector<MNode> cur;
    int last_base = -1;         // letztes Atom dieser Ebene: daran hängen Hoch-/Tiefstellungen
    auto flush = [&] {
        size_t before = out.size();
        if (!cur.empty()) make_atom(cur, lv, true, out);
        if (out.size() > before) last_base = (int)out.size() - 1;
        cur.clear();
    };
    auto attach = [&](size_t first_new, int base, int rel) {
        if (base >= 0 && out.size() > first_new) {
            out[first_new].rel_to = base;
            out[first_new].rel = rel;
        }
    };
    for (auto& n : kids) {
        switch (n.k) {
            case MNode::Sym:
                cur.push_back(n);
                break;
            case MNode::Space:
                if (n.name == "hard") flush();      // \, \quad trennen Textstücke
                else cur.push_back(n);
                break;
            case MNode::Row:
                if (only_plain(n.kids)) {
                    cur.push_back(n);
                } else {
                    flush();
                    size_t before = out.size();
                    collect_atoms(n.kids, lv, out);
                    if (out.size() > before) last_base = (int)out.size() - 1;
                }
                break;
            case MNode::Sup:
            case MNode::Sub: {
                flush();
                size_t before = out.size();
                collect_atoms(n.kids, lv == LV_ANY ? lv : lv + (n.k == MNode::Sup ? 1 : -1), out);
                attach(before, last_base, REL_SCRIPT);
                break;
            }
            case MNode::Frac: {
                flush();
                size_t n0 = out.size();
                collect_atoms({n.kids[0]}, lv == LV_ANY ? lv : lv + 1, out);
                size_t n1 = out.size();
                collect_atoms({n.kids[1]}, lv == LV_ANY ? lv : lv - 1, out);
                if (n1 > n0) attach(n1, (int)n0, n.name == "binom" ? REL_STACK : REL_FRAC);
                last_base = -1;
                break;
            }
            case MNode::Sqrt: {
                flush();
                Atom a;
                a.alts = normalized({RawVar{U"√", {0}}}, false);
                a.lv = (int8_t)lv;
                a.big = true;
                out.push_back(std::move(a));
                int root = (int)out.size() - 1;
                size_t before = out.size();
                if (n.kids.size() > 1) {        // Wurzelindex: klein, links oben am Wurzelzeichen
                    collect_atoms({n.kids[1]}, LV_ANY, out);
                    for (size_t k = before; k < out.size(); k++)
                        if (out[k].rel_to < 0) { out[k].rel_to = root; out[k].rel = REL_INDEX; }
                    before = out.size();
                }
                collect_atoms({n.kids[0]}, lv, out);
                attach(before, root, REL_AFTER);
                last_base = (int)out.size() - 1;
                break;
            }
            case MNode::Big: {
                flush();
                Atom a;
                a.alts = normalized(flatten(n, 0), false);
                a.font = FONT_BIGOP;
                a.font_chars = n.font_chars;
                a.lv = (int8_t)lv;
                a.big = true;
                out.push_back(std::move(a));
                last_base = (int)out.size() - 1;
                break;
            }
            case MNode::Styled:
                if (n.name == "pass") {
                    if (only_plain(n.kids[0].kids)) {
                        cur.push_back(n.kids[0]);
                    } else {
                        flush();
                        size_t before = out.size();
                        collect_atoms(n.kids[0].kids, lv, out);
                        if (out.size() > before) last_base = (int)out.size() - 1;
                    }
                } else {
                    flush();
                    Atom a;
                    a.alts = normalized(flatten(n, 0), false);
                    auto plain = flatten(n.kids[0], 0);
                    if (!plain.empty() && plain[0].s.size() == 1) {     // einzelner Buchstabe in passender Schrift
                        a.font = n.name == "bb" ? FONT_BB : n.name == "cal" ? FONT_CAL : FONT_FRAK;
                        a.font_chars = plain[0].s;
                    }
                    a.lv = (int8_t)lv;
                    if (!a.alts.empty()) {
                        out.push_back(std::move(a));
                        last_base = (int)out.size() - 1;
                    }
                }
                break;
        }
    }
    flush();
}

static void flat_nodes(const std::vector<MNode>& in, std::vector<MNode>& out) {
    for (auto& n : in) {
        if (n.k == MNode::Row) flat_nodes(n.kids, out);
        else out.push_back(n);
    }
}

// Feinere Zerlegung: an Klammern und Leerzeichen getrennt ("f(x)dx" -> "f", "(x)", "dx").
static std::vector<Atom> fine_atoms(const std::vector<Atom>& atoms) {
    std::vector<Atom> out;
    for (auto& a : atoms) {
        if (a.nodes.empty()) {
            out.push_back(a);
            out.back().whole = false;
            out.back().rel_to = -1;
            continue;
        }
        std::vector<MNode> nodes, cur;
        flat_nodes(a.nodes, nodes);
        auto flush = [&] {
            if (!cur.empty()) make_atom(cur, a.lv, false, out);
            cur.clear();
        };
        for (size_t i = 0; i < nodes.size(); i++) {
            const MNode& n = nodes[i];
            if (n.k == MNode::Space) { flush(); continue; }
            char32_t c = n.alts.empty() || n.alts[0].empty() ? 0 : n.alts[0][0];
            if (c == '(' || c == '[') {
                flush();
                char32_t close = c == '(' ? ')' : ']';
                for (; i < nodes.size(); i++) {
                    cur.push_back(nodes[i]);
                    if (nodes[i].k == MNode::Sym && !nodes[i].alts[0].empty() && nodes[i].alts[0][0] == close) break;
                }
                flush();
                continue;
            }
            cur.push_back(n);
        }
        flush();
    }
    return out;
}

// Feinste Zerlegung in einzelne Zeichen (Grenzen von Summen stehen im Text oft durcheinander).
// ------------------------------------------------------------------ Einstieg
// Lohnt es, die Eingabe zusätzlich als Formel zu suchen? Nur wenn die Deutung wirklich etwas
// Mathematisches enthält: ein Formelzeichen (∈, α, ∑ …), Hoch-/Tiefstellung, einen Bruch oder eine
// besondere Schrift. Gewöhnlicher Text, in dem bloß Leerraum anders gedeutet würde ("a wide
// class"), wird nur als Text gesucht – sonst gäbe es Zufallstreffer auf Bruchstücke.
static bool has_math_content(const Query& mq, const Query& tq, bool latex) {
    for (auto& v : mq.variants) {
        // Mit \ ist LaTeX gemeint: jede Deutung, die nicht einfach der getippte Text ist, zählt
        if (latex && v.s != tq.text) return true;
        for (auto l : v.lv)
            if (l != 0 && l != LV_ANY) return true;
        for (char32_t c : v.s)
            if (c >= 0x80 && tq.text.find(c) == std::u32string::npos) return true;
        // Ein Name wurde zu einem ASCII-Zeichen ("A without B" -> A\B, "a divides b" -> a|b). Das
        // Wort allein ("minus") soll aber nicht jeden Strich finden.
        if (v.s.size() >= 3)
            for (char32_t c : v.s)
                if (!g_unichar_isalnum((gunichar)c) && tq.text.find(c) == std::u32string::npos) return true;
    }
    for (auto& a : mq.atoms)
        if (a.big || a.font || a.rel == REL_FRAC || a.rel == REL_STACK || a.rel == REL_SCRIPT) return true;
    return false;
}

static Query parse(const std::string& raw, QueryMode mode, bool case_sensitive, bool from_auto, bool plain_slash);

Query parse_query(const std::string& raw, QueryMode mode, bool case_sensitive) {
    return parse(raw, mode, case_sensitive, false, false);
}

static Query parse(const std::string& raw, QueryMode mode, bool case_sensitive, bool from_auto, bool plain_slash) {
    Query q;
    q.case_sensitive = case_sensitive;
    std::u32string u = to_u32(raw);
    if (mode == QueryMode::Auto || mode == QueryMode::Text) {
        q.used = QueryMode::Text;
        normalize_query(u, nullptr, q.text, q.gaps, nullptr);
        q.lead = !u.empty() && u.front() == ' ';
        q.trail = !u.empty() && u.back() == ' ';
        if (mode == QueryMode::Auto) {
            // Eine Suche für alles: die Eingabe wird als Text gesucht und zusätzlich als Formel
            // gedeutet – mit \ als LaTeX, sonst als Typst (dort sind auch LaTeX-Namen wie infty
            // bekannt). So findet "in" auch ∈, "alpha" auch α und "x^2" das hochgestellte x².
            QueryMode fm = raw.find('\\') != std::string::npos ? QueryMode::Latex : QueryMode::Typst;
            Query fq;
            if (u.size() <= 200) fq = parse(raw, fm, true, true, false);      // längere Eingaben sind Text, keine Formel
            if (fq.math && !fq.empty() && has_math_content(fq, q, fm == QueryMode::Latex)) q.formula = std::make_shared<Query>(std::move(fq));
        }
        return q;
    }
    q.used = mode;
    q.math = true;
    q.case_sensitive = true;        // in Formeln sind n und N verschiedene Dinge
    std::vector<MNode> kids;
    if (mode == QueryMode::Latex) {
        LatexParser p{u};
        kids = p.parse(false);
    } else {
        TypstParser p{u};
        p.plain_slash = plain_slash;
        while (p.i < p.s.size()) {
            auto part = p.parse("");
            kids.insert(kids.end(), part.begin(), part.end());
        }
        if (p.saw_slash && !plain_slash) {
            Query alt = parse(raw, mode, case_sensitive, true, true);
            if (!alt.empty()) q.inline_slash = std::make_shared<Query>(std::move(alt));
        }
    }
    // Ein einzelnes Zeichen ("times", "\\cdot") meint genau dieses, nicht jede Schreibweise des Malpunkts
    if (!(kids.size() == 1 && kids[0].k == MNode::Sym)) relax(kids);
    q.tree = row(kids);
    std::vector<RawVar> raw_vars;
    for (int m = 0; m < 5; m++)
        for (int sc = 1; sc >= 0; sc--) {
            g_mult = m;
            g_script = sc;
            for (auto& v : flatten(q.tree, 0)) push_unique(raw_vars, std::move(v));
        }
    g_mult = g_script = -1;
    for (auto& v : flatten(q.tree, 0)) push_unique(raw_vars, std::move(v));     // dann die Mischungen
    q.variants = normalized(raw_vars, true);
    if (!from_auto) {   // wörtlich, falls das PDF tatsächlich "x_1" enthält (Quelltext-Listings); in der
                        // gemeinsamen Suche findet das schon die Textsuche, dort mit Wortgrenzen
        Variant lit;
        std::vector<uint8_t> gaps;
        normalize_query(u, nullptr, lit.s, gaps, nullptr);
        bool dup = lit.s.empty();
        for (auto& v : q.variants) dup = dup || v.s == lit.s;
        if (!dup && q.variants.size() < MAX_VARIANTS) q.variants.push_back(std::move(lit));
    }
    std::vector<Atom> atoms;
    collect_atoms(kids, 0, atoms);
    bool any_font = std::any_of(atoms.begin(), atoms.end(), [](const Atom& a) { return a.font != 0; });
    if (atoms.size() >= 2 || any_font) {
        q.atoms = atoms;
        q.fine = fine_atoms(atoms);
        if (q.fine.size() <= atoms.size()) q.fine.clear();
    }
    for (size_t i = 0; i < raw_vars.size() && i < 4; i++) {
        std::u32string shown;
        for (char32_t c : raw_vars[i].s)
            if (c != ' ') shown.push_back(c);
        if (shown.empty()) continue;
        if (!q.describe.empty()) q.describe += "   |   ";
        q.describe += to_u8(shown);
    }
    return q;
}

// ------------------------------------------------------------------ Atome über ihre Lage verbinden
static bool overlap(const Rect& a, const Rect& b, float part) {
    float w = std::min(a.x1, b.x1) - std::max(a.x0, b.x0);
    float h = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
    if (w <= 0 || h <= 0) return false;
    float small = std::min(a.w() * a.h(), b.w() * b.h());
    return w * h > part * small;
}

// Liegen zwei Rechtecke nah genug beieinander, um zu einer Formel zu gehören?
static bool near(const Rect& a, const Rect& b) {
    float h = std::max({a.h(), b.h(), 8.0f});
    float mx = 1.5f * h + 4, my = 1.6f * h + 3;
    return !(b.x0 > a.x1 + mx || b.x1 < a.x0 - mx || b.y0 > a.y1 + my || b.y1 < a.y0 - my);
}

// Passt die Lage zweier Teile zu ihrer Rolle in der Formel (hoch/tief, links/rechts)?
static bool consistent(const PageText& pt, const Atom& a, const Match& ma, const Atom& b, const Match& mb) {
    if (a.lv == LV_ANY || b.lv == LV_ANY) return true;
    if (a.lv == b.lv) {     // gleiche Ebene: Reihenfolge von links nach rechts, wenn auf einer Höhe
        float ov = std::min(ma.box.y1, mb.box.y1) - std::max(ma.box.y0, mb.box.y0);
        if (ov > 0.5f * std::min(ma.box.h(), mb.box.h())) return ma.box.x0 <= mb.box.x0 + 1.0f;
        return true;
    }
    // Für große Operatoren (∑, ∫ aus TeX-Erweiterungsschriften) ist der gemeldete Zeichenrahmen
    // unzuverlässig – das Zeichen hängt weit unter seiner Grundlinie, je nach Schrift verschieden.
    // Dort entscheidet nur die Nähe (related) und die Lage der Grenzen zueinander.
    // Dasselbe gilt für die großen Klammern aus diesen Schriften.
    auto hanging = [&](const Match& m) {
        return m.g0 < pt.g.size() && pt.g[m.g0].font < pt.fclass.size() && (pt.fclass[pt.g[m.g0].font] & (1 << FONT_BIGOP));
    };
    if (a.big || b.big || hanging(ma) || hanging(mb)) return true;
    float tol = 0.08f * std::max({ma.size, mb.size, 1.0f});
    return b.lv > a.lv ? mb.base < ma.base - tol : mb.base > ma.base + tol;
}

// Hängt ein Teil an einem anderen (Exponent an der Basis, Nenner unter dem Zähler, Radikand hinter
// der Wurzel), müssen beide auch auf der Seite so zueinander stehen.
static bool related(const PageText& pt, const Atom& child, const Match& mc, const Atom& base, const Match& mb) {
    float sz = std::max({mb.size, mc.size, 4.0f});
    float gap = mc.box.x0 - mb.box.x1;
    switch (child.rel) {
        case REL_AFTER: {
            float ov = std::min(mc.box.y1, mb.box.y1) - std::max(mc.box.y0, mb.box.y0);
            return ov > 0 && gap > -0.6f * sz && gap < 0.35f * sz;
        }
        case REL_SCRIPT:
            if (base.big) {     // Grenzen stehen über/unter oder neben dem Operator
                // Verlässlich ist nur die Grundlinie des Operators (TeX hängt das Zeichen darunter,
                // OpenType-Schriften setzen es mittig): die obere Grenze steht höchstens 1,35
                // Schriftgrößen darüber und kaum darunter, die untere immer darunter. Das hält die
                // Grenzen einer Formel aus der Zeile darüber oder darunter heraus.
                if (child.lv != LV_ANY && base.lv != LV_ANY) {
                    float d = (mc.base - mb.base) / std::max(mb.size, 4.0f);
                    if (child.lv > base.lv && (d < -1.35f || d > 0.4f)) return false;
                    if (child.lv < base.lv && d < 0.1f) return false;
                    // Grenzen sind kleiner gesetzt und stehen nicht ganz links vom Operator: das
                    // Wort davor in derselben Zeile ("and ∑") ist keine
                    // (in Winzschrift gibt es keine kleinere Stufe mehr: dort zählt nur die Lage)
                    if ((mb.size > 6.5f && mc.size > 0.9f * mb.size) || mc.box.x1 <= mb.box.x0) return false;
                }
                return mc.box.x0 < mb.box.x1 + sz && mc.box.x1 > mb.box.x0 - sz &&
                       mc.box.y1 > mb.box.y0 - 1.5f * sz && mc.box.y0 < mb.box.y1 + 3.0f * sz;
            }
            return gap > -0.6f * sz && gap < 0.9f * sz && fabsf(mc.base - mb.base) < 0.9f * sz;
        case REL_INDEX:
            return mc.size < 0.85f * mb.size && mc.box.x1 > mb.box.x0 - 0.3f * sz && mc.box.x0 < mb.box.x1 &&
                   mc.box.y1 > mb.box.y0 - 0.5f * sz && mc.box.y0 < mb.box.y1;
        case REL_FRAC:
        case REL_STACK:
            if (!(mc.box.x0 < mb.box.x1 + sz && mc.box.x1 > mb.box.x0 - sz && mc.base > mb.base + 0.3f * sz &&
                  mc.base - mb.base < 3.0f * sz))
                return false;
            if (child.rel == REL_STACK) {       // Binomialkoeffizient: mittig übereinander, ohne Strich
                float cu = (mb.box.x0 + mb.box.x1) / 2, cl = (mc.box.x0 + mc.box.x1) / 2;
                return fabsf(cu - cl) < 0.3f * std::max(mb.box.w(), mc.box.w()) + 0.15f * sz &&
                       mc.base - mb.base < 1.9f * sz && !pt.rule_between(mb.box, mc.box);
            }
            // Zwischen Zähler und Nenner muss ein Bruchstrich liegen
            return pt.rule_between(mb.box, mc.box);
    }
    return true;
}

static bool pair_ok(const PageText& pt, const std::vector<Atom>& atoms, size_t i, const Match& mi, size_t j,
                    const Match& mj) {
    if (!(i < j ? consistent(pt, atoms[i], mi, atoms[j], mj) : consistent(pt, atoms[j], mj, atoms[i], mi))) return false;
    if (atoms[j].rel_to == (int)i && !related(pt, atoms[j], mj, atoms[i], mi)) return false;
    if (atoms[i].rel_to == (int)j && !related(pt, atoms[i], mi, atoms[j], mj)) return false;
    return true;
}

// Kandidaten eines Atoms in einem Raster: auf dichten Seiten (zehntausende Zeichen) wird für jede
// Gruppe nur angesehen, was in ihrer Nähe liegt.
struct Grid {
    static constexpr float CELL = 48;
    int nx = 1, ny = 1;
    std::vector<std::vector<uint32_t>> cells;
    void build(const std::vector<Match>& ms) {
        float mx = 0, my = 0;
        for (auto& m : ms) { mx = std::max(mx, m.box.x1); my = std::max(my, m.box.y1); }
        nx = std::clamp((int)(mx / CELL) + 1, 1, 700);
        ny = std::clamp((int)(my / CELL) + 1, 1, 700);
        cells.assign((size_t)nx * ny, {});
        for (uint32_t i = 0; i < ms.size(); i++) cells[cell(ms[i].box.x0, ms[i].box.y0)].push_back(i);
    }
    int cx(float x) const { return std::clamp((int)(x / CELL), 0, nx - 1); }
    int cy(float y) const { return std::clamp((int)(y / CELL), 0, ny - 1); }
    size_t cell(float x, float y) const { return (size_t)cy(y) * nx + cx(x); }
};

static std::vector<std::vector<Match>> chain(const PageText& pt, const std::vector<Atom>& atoms,
                                             bool cs, bool honor_whole) {
    std::vector<std::vector<Match>> cands(atoms.size()), found;
    std::vector<Grid> grids(atoms.size());
    float hmax = 8;
    for (size_t k = 0; k < atoms.size(); k++) {
        std::vector<Match> all;
        for (auto& v : atoms[k].alts) pt.find(v.s, nullptr, false, false, cs, (atoms[k].whole && honor_whole) || v.whole, nullptr, all, nullptr, v.whole);
        if (atoms[k].font) pt.font_glyphs(atoms[k].font, atoms[k].font_chars, all);
        // dieselbe Stelle über mehrere Schreibweisen gefunden: nur einmal
        std::sort(all.begin(), all.end(), [](const Match& a, const Match& b) { return a.g0 != b.g0 ? a.g0 < b.g0 : a.g1 < b.g1; });
        for (auto& m : all) {
            if (!cands[k].empty() && m.g0 <= cands[k].back().g1 && overlap(m.box, cands[k].back().box, 0.8f)) continue;
            cands[k].push_back(m);
            hmax = std::max(hmax, std::min(m.box.h(), 60.0f));
        }
        if (cands[k].empty()) return found;
        grids[k].build(cands[k]);
    }
    size_t anchor = 0;
    for (size_t k = 1; k < cands.size(); k++)
        if (cands[k].size() < cands[anchor].size()) anchor = k;
    // near() lässt höchstens diesen Abstand zu (Rahmen großer Operatoren sind höher als hmax; für
    // sie gilt die großzügige Obergrenze)
    float reach_x = 1.5f * 60 + 4, reach_y = 1.6f * 60 + 3;
    if (hmax < 60) { reach_x = 1.5f * hmax + 4; reach_y = 1.6f * hmax + 3; }
    size_t budget = 30'000'000;     // Vergleiche je Seite; danach bleibt es bei dem, was gefunden ist
    Grid seen;                      // Rahmen schon gefundener Gruppen
    std::vector<Match> seen_boxes;
    seen.nx = seen.ny = 1;
    for (auto& gr : grids) { seen.nx = std::max(seen.nx, gr.nx); seen.ny = std::max(seen.ny, gr.ny); }
    seen.cells.assign((size_t)seen.nx * seen.ny, {});
    std::vector<Rect> unions;
    std::vector<int> pick(atoms.size());
    for (auto& start : cands[anchor]) {
        if (!budget) break;
        std::fill(pick.begin(), pick.end(), -1);
        std::vector<std::pair<size_t, Match>> group = {{anchor, start}};
        Rect around = start.box;
        pick[anchor] = 0;
        while (group.size() < atoms.size()) {
            // Von dem, was schon steht, nach außen wachsen: das nächstgelegene passende Teil
            // eines noch fehlenden Atoms dazunehmen.
            float best_d = 1e30f;
            size_t best_k = 0;
            const Match* best = nullptr;
            for (size_t k = 0; k < atoms.size(); k++) {
                if (pick[k] >= 0) continue;
                // ein Teil, das an einem anderen hängt (Exponent, Nenner), erst nach diesem: sonst
                // landet bei gleichen Teilen (drei "2") eines an der falschen Stelle
                if (atoms[k].rel_to >= 0 && pick[atoms[k].rel_to] < 0) continue;
                const Grid& gr = grids[k];
                // die Zelle richtet sich nach der linken oberen Ecke; hohe/breite Rahmen reichen weiter
                int x0 = gr.cx(around.x0 - reach_x - 2 * Grid::CELL), x1 = gr.cx(around.x1 + reach_x);
                int y0 = gr.cy(around.y0 - reach_y - 2 * Grid::CELL), y1 = gr.cy(around.y1 + reach_y);
                for (int yy = y0; yy <= y1; yy++)
                    for (int xx = x0; xx <= x1; xx++)
                        for (uint32_t bi : gr.cells[(size_t)yy * gr.nx + xx]) {
                            const Match& b = cands[k][bi];
                            float d = 1e30f;
                            bool ok = true;
                            for (auto& [gk, u] : group) {
                                if (budget) budget--;
                                // dasselbe Zeichen nicht für zwei Teile (über den Zeichenbereich: Rahmen großer
                                // Operatoren überdecken oft ihre Grenzen)
                                if ((b.g0 <= u.g1 && u.g0 <= b.g1) || !pair_ok(pt, atoms, gk, u, k, b)) { ok = false; break; }
                                if (near(u.box, b.box)) {
                                    float dx = (b.box.x0 + b.box.x1 - u.box.x0 - u.box.x1) / 2;
                                    float dy = (b.box.y0 + b.box.y1 - u.box.y0 - u.box.y1) / 2;
                                    d = std::min(d, dx * dx + dy * dy);
                                }
                            }
                            // bei gleichem Abstand entscheidet die Lesereihenfolge (das Raster liefert sie nicht)
                            if (ok && (d < best_d || (d == best_d && d < 1e30f && best && b.g0 < best->g0))) {
                                best_d = d;
                                best_k = k;
                                best = &b;
                            }
                        }
            }
            if (!best || !budget) break;
            pick[best_k] = 0;
            group.push_back({best_k, *best});
            around.join(best->box);
        }
        if (group.size() < atoms.size()) continue;
        std::vector<Match> ordered(atoms.size());
        Rect uni = group[0].second.box;
        for (auto& [k, m] : group) {
            ordered[k] = m;
            uni.join(m.box);
        }
        bool dup = false;
        int ux0 = seen.cx(uni.x0 - 4 * Grid::CELL), ux1 = seen.cx(uni.x1), uy0 = seen.cy(uni.y0 - 4 * Grid::CELL), uy1 = seen.cy(uni.y1);
        for (int yy = uy0; yy <= uy1 && !dup; yy++)
            for (int xx = ux0; xx <= ux1 && !dup; xx++)
                for (uint32_t ui : seen.cells[(size_t)yy * seen.nx + xx])
                    if (overlap(uni, unions[ui], 0.5f)) { dup = true; break; }
        if (dup) continue;
        seen.cells[seen.cell(uni.x0, uni.y0)].push_back((uint32_t)unions.size());
        unions.push_back(uni);
        found.push_back(std::move(ordered));
    }
    return found;
}

void search_page(const PageText& pt, const Query& q, int page, std::vector<Hit>& out) {
    if (pt.norm.empty()) return;
    std::vector<Match> ms;
    size_t first_new = out.size();
    if (!q.math) {
        pt.find(q.text, &q.gaps, q.lead, q.trail, q.case_sensitive, false, nullptr, ms);
        // "ab" und "a b" finden auch "a·b": noch einmal im Text ohne Malzeichen
        PageText::Stream bare;
        if (q.text.size() >= 2 && q.text.find_first_of(U"\u00b7*\u00d7") == std::u32string::npos &&
            pt.without_mult(bare, q.text.size())) {
            std::vector<Match> more;
            pt.find(q.text, &q.gaps, q.lead, q.trail, q.case_sensitive, false, nullptr, more, &bare);
            size_t have = ms.size();
            for (auto& m : more) {
                bool dup = false;
                for (size_t i = 0; i < have && !dup; i++) dup = m.g0 <= ms[i].g1 && ms[i].g0 <= m.g1;
                if (!dup) ms.push_back(m);
            }
            if (ms.size() > have) std::sort(ms.begin(), ms.end(), [](const Match& a, const Match& b) { return a.g0 < b.g0; });
        }
        for (auto& m : ms) {
            Hit h;
            h.page = page;
            h.rects = pt.line_rects(m.g0, m.g1);
            if (h.rects.empty()) continue;
            h.uni = m.box;
            h.g0 = m.g0;
            h.g1 = m.g1;
            out.push_back(std::move(h));
        }
        if (q.formula) {     // dazu das gleichnamige Formelzeichen, in Lesereihenfolge einsortiert
            search_page(pt, *q.formula, page, out);
            std::stable_sort(out.begin() + (std::ptrdiff_t)first_new, out.end(),
                             [](const Hit& a, const Hit& b) { return a.g0 < b.g0; });
            // Dieselbe Stelle kann als Wort und über die Zeichensuche gefunden sein: nur einmal zählen
            size_t w = first_new;
            for (size_t r = first_new; r < out.size(); r++) {
                if (w > first_new && out[r].g0 <= out[w - 1].g1) continue;
                if (w != r) out[w] = std::move(out[r]);
                w++;
            }
            out.resize(w);
        }
        return;
    }
    std::vector<Hit> hits;
    auto add = [&](Hit h) {
        for (auto& o : hits)
            if (overlap(h.uni, o.uni, 0.5f)) return;
        hits.push_back(std::move(h));
    };
    for (auto& v : q.variants) {
        ms.clear();
        pt.find(v.s, nullptr, false, false, q.case_sensitive, v.whole, v.lv.empty() ? nullptr : &v.lv, ms, nullptr, v.whole);
        for (auto& m : ms) {
            Hit h;
            h.page = page;
            h.rects = pt.line_rects(m.g0, m.g1);
            if (h.rects.empty()) continue;
            h.uni = m.box;
            h.g0 = m.g0;
            h.g1 = m.g1;
            add(std::move(h));
        }
    }
    // Im Suchtext ohne Malzeichen geschrieben ("ab"), auf der Seite mit ("a·b")
    PageText::Stream bare;
    size_t reach = 0;
    for (auto& v : q.variants) reach = std::max(reach, v.s.size());
    if (!pt.mults.empty() && pt.without_mult(bare, reach)) {
        for (auto& v : q.variants) {
            if (v.s.size() < 2 || v.s.find_first_of(U"\u00b7*\u00d7") != std::u32string::npos) continue;
            ms.clear();
            pt.find(v.s, nullptr, false, false, q.case_sensitive, v.whole, v.lv.empty() ? nullptr : &v.lv, ms, &bare);
            for (auto& m : ms) {
                Hit h;
                h.page = page;
                h.rects = pt.line_rects(m.g0, m.g1);
                if (h.rects.empty()) continue;
                h.uni = m.box;
                h.g0 = m.g0;
                h.g1 = m.g1;
                add(std::move(h));
            }
        }
    }
    if (!q.atoms.empty()) {
        // Erst mit "ganzes Wort" für kurze Teile, dann ohne, dann mit feinerer Zerlegung.
        // (Die gelockerten Stufen nur mit einem seltenen Ankerzeichen wie ∑ oder √, sonst gäbe es
        // zu viele Zufallstreffer.)
        bool anchored = std::any_of(q.atoms.begin(), q.atoms.end(), [](const Atom& a) { return a.big || a.font; });
        std::vector<std::vector<Match>> groups = chain(pt, q.atoms, q.case_sensitive, true);
        if (groups.empty() && anchored) groups = chain(pt, q.atoms, q.case_sensitive, false);
        if (groups.empty() && anchored && !q.fine.empty()) groups = chain(pt, q.fine, q.case_sensitive, false);
        for (auto& g : groups) {
            Hit h;
            h.page = page;
            h.uni = g[0].box;
            h.g0 = g[0].g0;
            h.g1 = g[0].g1;
            for (auto& m : g) {
                h.rects.push_back(m.box);
                h.uni.join(m.box);
                if (m.g0 < h.g0) { h.g0 = m.g0; h.g1 = m.g1; }
            }
            add(std::move(h));
        }
    }
    if (q.inline_slash) {
        std::vector<Hit> more;
        search_page(pt, *q.inline_slash, page, more);
        for (auto& h : more) add(std::move(h));
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        return a.uni.y0 != b.uni.y0 ? a.uni.y0 < b.uni.y0 : a.uni.x0 < b.uni.x0;
    });
    for (auto& h : hits) out.push_back(std::move(h));
}

}  // namespace boarsview
