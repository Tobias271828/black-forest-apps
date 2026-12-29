// Kachel-Renderer: Seiten werden in Kacheln (Gerätepixel) von Hintergrund-Threads gerendert und
// als GdkTexture im Hauptthread gecacht (LRU mit Speicherbudget). Die Ansichten melden bei jedem
// Zeichnen, welche Kacheln sie brauchen; gerendert wird nur, was aktuell gewünscht ist.
#pragma once
#include "pdfdoc.h"

#include <gtk/gtk.h>

#include <condition_variable>
#include <functional>
#include <thread>
#include <unordered_set>

namespace boarsview {

constexpr int TILE_W = 1024;
constexpr int TILE_H = 512;

struct TileKey {
    int page = 0;
    uint32_t ver = 0;       // Fassung der Seite (ändert sich mit Anmerkungen)
    int zq = 0;             // Gerätepixel je pt * 1000
    int tx = 0, ty = 0;
    bool dark = false;
    bool operator==(const TileKey& o) const {
        return page == o.page && ver == o.ver && zq == o.zq && tx == o.tx && ty == o.ty && dark == o.dark;
    }
};

struct TileKeyHash {
    size_t operator()(const TileKey& k) const {
        size_t h = (size_t)k.page * 1000003u;
        h ^= (size_t)k.zq * 7919u + (size_t)k.tx * 31u + (size_t)k.ty * 131071u + k.ver * 17u + (k.dark ? 0x9e3779b9u : 0);
        return h;
    }
};

struct Want {
    TileKey key;
    int prio;               // kleiner = dringender
};

struct CachedTile {
    TileKey key;
    GdkTexture* tex;
};

class Renderer : public std::enable_shared_from_this<Renderer> {
public:
    static std::shared_ptr<Renderer> create(std::shared_ptr<Document> doc, std::function<void(const TileKey*)> on_ready);
    ~Renderer();

    // Alles Folgende nur im Hauptthread.
    GdkTexture* get(const TileKey& key);                        // geliehen, nullptr: noch nicht da
    void set_wanted(const void* view, std::vector<Want> wants);
    void drop_view(const void* view);
    // Kacheln derselben Seite in einer anderen Fassung/Zoomstufe (Platzhalter, bis die neuen da sind)
    void fallback(int page, const TileKey& not_like, std::vector<CachedTile>& out);
    void shutdown();
    void adopt(Renderer& old);      // nach dem Neuladen: alte Kacheln als Platzhalter übernehmen
    void set_on_ready(std::function<void(const TileKey*)> f) { on_ready_ = std::move(f); }
    bool has(const TileKey& key) const { return cache_.count(key) != 0; }

    static void tile_rect(const Size& page, int zq, int tx, int ty, int& x, int& y, int& w, int& h);

private:
    Renderer() = default;
    void worker();
    void store(const TileKey& key, GdkTexture* tex, size_t bytes);

    std::shared_ptr<Document> doc_;
    std::function<void(const TileKey*)> on_ready_;

    struct Entry { GdkTexture* tex; size_t bytes; std::list<TileKey>::iterator pos; };
    void touch(Entry& e);
    void remove(const TileKey& key);
    std::unordered_map<TileKey, Entry, TileKeyHash> cache_;     // Hauptthread
    std::list<TileKey> lru_;                                    // älteste zuerst
    std::unordered_map<int, std::vector<TileKey>> by_page_;
    size_t bytes_ = 0;

    std::mutex mu_;
    std::condition_variable cv_;
    std::unordered_map<const void*, std::vector<Want>> wants_;
    std::unordered_set<TileKey, TileKeyHash> have_, inflight_;
    std::unordered_map<TileKey, fz_cookie*, TileKeyHash> running_;     // was gerade gerendert wird (zum Abbrechen)
    void abort_unwanted();      // mit gehaltenem mu_
    bool closed_ = false;
};

}  // namespace boarsview
