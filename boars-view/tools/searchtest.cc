// Kleines Prüfwerkzeug ohne Oberfläche: Index aufbauen, suchen, Treffer ausgeben.
#include "../src/mathquery.h"
#include <chrono>
#include <cstdio>
using namespace boarsview;
int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "searchtest datei.pdf [suchtext] [auto|text|latex|typst]\n"); return 2; }
    std::string err; bool need_pw = false;
    auto t0 = std::chrono::steady_clock::now();
    auto doc = Document::open(argv[1], "", err, need_pw);
    if (!doc) { fprintf(stderr, "Fehler: %s\n", err.c_str()); return 1; }
    auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };
    printf("%d Seiten, geöffnet in %.1f ms\n", doc->n, ms());
    SearchIndex index(doc);
    std::atomic<bool> cancel{false};
    size_t chars = 0;
    for (int i = 0; i < doc->n; i++) { auto p = index.wait(i, cancel); if (p) chars += p->g.size(); }
    printf("Index: %zu Zeichen nach %.1f ms\n", chars, ms());
    if (argc < 3) {
        auto p = index.get(0);
        if (p) printf("%s\n", p->text(0, std::min<size_t>(p->g.size(), 600)).c_str());
        auto pd = doc->page(0);
        printf("Seite 1: %zu Links, %zu Anmerkungen\n", pd->links.size(), pd->annots.size());
        for (size_t i = 0; i < pd->links.size() && i < 5; i++)
            printf("  Link -> Seite %d (%.1f, %.1f) %s\n", pd->links[i].page + 1, pd->links[i].x, pd->links[i].y, pd->links[i].uri.c_str());
        return 0;
    }
    QueryMode mode = QueryMode::Auto;
    if (argc > 3) { std::string m = argv[3]; mode = m == "text" ? QueryMode::Text : m == "latex" ? QueryMode::Latex : m == "typst" ? QueryMode::Typst : QueryMode::Auto; }
    Query q = parse_query(argv[2], mode, false);
    printf("Modus %d, gesucht: %s%s%s\n", (int)q.used, q.math ? q.describe.c_str() : argv[2], q.formula ? "  + Formel: " : "", q.formula ? q.formula->describe.c_str() : "");
    auto t1 = std::chrono::steady_clock::now();
    std::vector<Hit> hits;
    for (int i = 0; i < doc->n; i++) if (auto p = index.get(i)) search_page(*p, q, i, hits);
    double dt = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    printf("%zu Treffer in %.2f ms\n", hits.size(), dt);
    for (size_t i = 0; i < hits.size() && i < 12; i++) {
        auto p = index.get(hits[i].page);
        std::string a, b, c; p->snippet(hits[i].g0, hits[i].g1, 25, a, b, c);
        printf("  S. %d (%.0f, %.0f): %s[%s]%s\n", hits[i].page + 1, hits[i].uni.x0, hits[i].uni.y0, a.c_str(), b.c_str(), c.c_str());
    }
    return 0;
}
