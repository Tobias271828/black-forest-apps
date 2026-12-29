#include "render.h"

#include <algorithm>

namespace boarsview {

static const size_t CACHE_BYTES = 320u << 20;
static const size_t CACHE_MIN_TILES = 24;

std::shared_ptr<Renderer> Renderer::create(std::shared_ptr<Document> doc, std::function<void(const TileKey*)> on_ready) {
    std::shared_ptr<Renderer> r(new Renderer);
    r->doc_ = std::move(doc);
    r->on_ready_ = std::move(on_ready);
    int n = std::clamp((int)std::thread::hardware_concurrency() - 2, 2, 6);
    for (int i = 0; i < n; i++) {
        std::thread t([self = r] { self->worker(); });      // hält den Renderer am Leben, bis er endet
        t.detach();
    }
    return r;
}

Renderer::~Renderer() {
    for (auto& [k, e] : cache_) g_object_unref(e.tex);
}

void Renderer::shutdown() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        closed_ = true;
        wants_.clear();
        for (auto& [key, cookie] : running_) cookie->abort = 1;
    }
    cv_.notify_all();
    on_ready_ = nullptr;
}

void Renderer::tile_rect(const Size& page, int zq, int tx, int ty, int& x, int& y, int& w, int& h) {
    double dpp = zq / 1000.0;
    int pw = std::max(1, (int)std::ceil(page.w * dpp - 1e-6));
    int ph = std::max(1, (int)std::ceil(page.h * dpp - 1e-6));
    x = tx * TILE_W;
    y = ty * TILE_H;
    w = std::clamp(pw - x, 0, TILE_W);
    h = std::clamp(ph - y, 0, TILE_H);
}

void Renderer::touch(Entry& e) { lru_.splice(lru_.end(), lru_, e.pos); }

GdkTexture* Renderer::get(const TileKey& key) {
    auto it = cache_.find(key);
    if (it == cache_.end()) return nullptr;
    touch(it->second);
    return it->second.tex;
}

void Renderer::fallback(int page, const TileKey& not_like, std::vector<CachedTile>& out) {
    // Alle anderen Fassungen dieser Seite, grob vor fein: schärfere Kacheln übermalen unschärfere,
    // und wo die vorige Zoomstufe Lücken hat, scheint wenigstens die Miniatur durch.
    auto pg = by_page_.find(page);
    if (pg == by_page_.end()) return;
    size_t first = out.size();
    for (auto& k : pg->second) {
        if (k.zq == not_like.zq && k.ver == not_like.ver && k.dark == not_like.dark) continue;
        Entry& e = cache_.find(k)->second;
        touch(e);       // solange sie gebraucht werden, nicht verdrängen
        out.push_back(CachedTile{k, e.tex});
    }
    std::sort(out.begin() + (std::ptrdiff_t)first, out.end(), [&](const CachedTile& a, const CachedTile& b) {
        bool da = a.key.dark == not_like.dark, db = b.key.dark == not_like.dark;
        if (da != db) return db;                                    // falsches Farbschema zuunterst
        if (a.key.zq != b.key.zq) return a.key.zq < b.key.zq;
        return a.key.ver + 1 < b.key.ver + 1;                       // übernommene (UINT32_MAX) unter die echten
    });
}

void Renderer::set_wanted(const void* view, std::vector<Want> wants) {
    bool work = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (closed_) return;
        for (auto& w : wants)
            if (!have_.count(w.key) && !inflight_.count(w.key)) { work = true; break; }
        wants_[view] = std::move(wants);
        abort_unwanted();
    }
    if (work) cv_.notify_all();     // nur wecken, wenn es wirklich etwas Neues zu rendern gibt
}

void Renderer::drop_view(const void* view) {
    std::lock_guard<std::mutex> lk(mu_);
    wants_.erase(view);
    abort_unwanted();
}

// Was keine Ansicht mehr haben will (weitergeblättert, Zoom geändert), nicht zu Ende rendern: auf
// aufwendigen Seiten blockierte es sonst die Threads für das, was jetzt zu sehen ist.
void Renderer::abort_unwanted() {
    for (auto& [key, cookie] : running_) {
        bool wanted = false;
        for (auto& [view, list] : wants_) {
            for (auto& w : list)
                if (w.key == key) { wanted = true; break; }
            if (wanted) break;
        }
        if (!wanted) cookie->abort = 1;
    }
}

void Renderer::remove(const TileKey& key) {
    auto it = cache_.find(key);
    if (it == cache_.end()) return;
    bytes_ -= it->second.bytes;
    g_object_unref(it->second.tex);
    lru_.erase(it->second.pos);
    auto& v = by_page_[key.page];
    v.erase(std::find(v.begin(), v.end(), key));
    if (v.empty()) by_page_.erase(key.page);
    cache_.erase(it);
}

void Renderer::adopt(Renderer& old) {
    // Die Kacheln des vorigen Stands unter einer Fassung ablegen, die keine Seite je hat: sie
    // dienen nur noch als Platzhalter (fallback) und altern normal aus dem Speicher.
    // Erst der Stand von eben, dann ältere Platzhalter nur, wo noch nichts liegt: sonst zeigte jedes
    // Neuladen wieder das Bild vom ersten Laden.
    for (int pass = 0; pass < 2; pass++)
        for (auto& k : old.lru_) {
            if ((k.ver == UINT32_MAX) != (pass == 1) || k.page >= doc_->n) continue;
            Entry& e = old.cache_.find(k)->second;
            TileKey nk = k;
            nk.ver = UINT32_MAX;
            if (cache_.count(nk)) {
                if (pass == 1) continue;
                remove(nk);         // eine jüngere Fassung derselben Kachel ersetzt die ältere
            }
            cache_[nk] = Entry{(GdkTexture*)g_object_ref(e.tex), e.bytes, lru_.insert(lru_.end(), nk)};
            by_page_[nk.page].push_back(nk);
            bytes_ += e.bytes;
        }
}

void Renderer::store(const TileKey& key, GdkTexture* tex, size_t bytes) {
    remove(key);
    cache_[key] = Entry{tex, bytes, lru_.insert(lru_.end(), key)};
    by_page_[key.page].push_back(key);
    bytes_ += bytes;
    std::vector<TileKey> evicted;
    while (bytes_ > CACHE_BYTES && cache_.size() > CACHE_MIN_TILES && !(lru_.front() == key)) {
        evicted.push_back(lru_.front());
        remove(evicted.back());
    }
    if (evicted.empty()) return;
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& k : evicted) have_.erase(k);
}

struct Finished {
    std::shared_ptr<Renderer> r;
    TileKey key;
    GdkTexture* tex;
    size_t bytes;
    bool stale;         // die Seite hat inzwischen eine neue Fassung
    bool aborted;       // abgebrochen, weil niemand die Kachel mehr wollte
};

void Renderer::worker() {
    while (true) {
        TileKey key;
        {
            std::unique_lock<std::mutex> lk(mu_);
            while (true) {
                if (closed_) return;
                const Want* best = nullptr;
                for (auto& [view, list] : wants_)
                    for (auto& w : list)
                        if ((!best || w.prio < best->prio) && !have_.count(w.key) && !inflight_.count(w.key)) best = &w;
                if (best) {
                    key = best->key;
                    break;
                }
                cv_.wait(lk);
            }
            inflight_.insert(key);
        }
        GdkTexture* tex = nullptr;
        size_t bytes = 0;
        fz_cookie cookie = {};
        {
            std::lock_guard<std::mutex> lk(mu_);
            running_[key] = &cookie;
        }
        auto pd = doc_->page(key.page);
        bool stale = pd && pd->ver != key.ver;
        if (pd && !stale) {
            int x, y, w, h;
            tile_rect(doc_->size(key.page), key.zq, key.tx, key.ty, x, y, w, h);
            if (w > 0 && h > 0) {
                unsigned char* buf = render_tile(*pd, key.zq / 1000.0, x, y, w, h, key.dark, &cookie);
                if (buf) {
                    bytes = (size_t)w * h * 3;
                    GBytes* gb = g_bytes_new_with_free_func(buf, bytes, free, buf);
                    tex = gdk_memory_texture_new(w, h, GDK_MEMORY_R8G8B8, gb, (gsize)w * 3);
                    g_bytes_unref(gb);
                }
            }
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            running_.erase(key);
        }
        auto* f = new Finished{shared_from_this(), key, tex, bytes, stale, cookie.abort != 0};
        g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
            Finished* f = (Finished*)data;
            Renderer* r = f->r.get();
            bool closed;
            {
                std::lock_guard<std::mutex> lk(r->mu_);
                r->inflight_.erase(f->key);
                closed = r->closed_;
                // sofort als vorhanden merken (sonst rendert ein anderer Thread die Kachel noch einmal);
                // nicht renderbare ebenso, damit sie nicht endlos wiederholt werden
                if (!f->stale && !f->aborted && !(f->tex && closed)) r->have_.insert(f->key);
                // Eine veraltete Fassung will niemand mehr: aus den Wunschlisten nehmen. Eine Ansicht,
                // die gerade nicht gezeichnet wird, fragte sie sonst endlos wieder an.
                if (f->stale)
                    for (auto& [view, list] : r->wants_)
                        std::erase_if(list, [&](const Want& w) { return w.key == f->key; });
            }
            if (f->aborted && !f->tex) {
                r->cv_.notify_all();        // falls die Kachel inzwischen doch wieder gewünscht ist
                delete f;
                return G_SOURCE_REMOVE;
            }
            if (f->tex && !closed) {
                r->store(f->key, f->tex, f->bytes);
                if (r->on_ready_) r->on_ready_(&f->key);
            } else if (f->tex) {
                g_object_unref(f->tex);
            } else if (!closed && r->on_ready_) {
                r->on_ready_(nullptr);     // Fassung veraltet: die Ansichten fragen neu an
            }
            delete f;
            return G_SOURCE_REMOVE;
        }, f, nullptr);
    }
}

}  // namespace boarsview
