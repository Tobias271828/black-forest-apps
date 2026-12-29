#include <algorithm>
#include <sys/stat.h>
#include <array>
#include <glib.h>
#include <unistd.h>
#include <fcntl.h>
#include "pdfdoc.h"
#include "textindex.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace boarsview {

// ------------------------------------------------------------------ Kontext
static std::mutex g_locks[FZ_LOCK_MAX];
static void lock_cb(void*, int i) { g_locks[i].lock(); }
static void unlock_cb(void*, int i) { g_locks[i].unlock(); }
static void quiet_cb(void*, const char* msg) {
    if (getenv("BOARSVIEW_DEBUG")) fprintf(stderr, "mupdf: %s\n", msg);
}

static fz_context* root_ctx() {
    static fz_locks_context locks = {nullptr, lock_cb, unlock_cb};
    static fz_context* root = [] {
        fz_context* c = fz_new_context(nullptr, &locks, 384u << 20);
        if (!c) { fprintf(stderr, "MuPDF konnte nicht gestartet werden\n"); abort(); }
        fz_register_document_handlers(c);
        fz_set_warning_callback(c, quiet_cb, nullptr);
        fz_set_error_callback(c, quiet_cb, nullptr);
        return c;
    }();
    return root;
}

struct CtxHolder {
    fz_context* c = nullptr;
    ~CtxHolder() { if (c) fz_drop_context(c); }
};
static thread_local CtxHolder t_ctx;

fz_context* ctx() {
    if (!t_ctx.c) t_ctx.c = fz_clone_context(root_ctx());
    return t_ctx.c;
}

void use_private_context() {
    if (t_ctx.c) return;
    fz_context* c = fz_new_context(nullptr, nullptr, 48u << 20);
    if (!c) return;     // dann eben der gemeinsame
    fz_register_document_handlers(c);
    fz_set_warning_callback(c, quiet_cb, nullptr);
    fz_set_error_callback(c, quiet_cb, nullptr);
    t_ctx.c = c;
}

static bool stat_sig(const std::string& path, int64_t& size, int64_t& mtime) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return false;
    size = (int64_t)st.st_size;
    mtime = (int64_t)st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec;
    return true;
}

void Document::note_disk() {
    if (!stat_sig(path, disk_size_, disk_mtime_)) disk_size_ = -1;
}

bool Document::disk_changed() const {
    int64_t s, m;
    return disk_size_ >= 0 && stat_sig(path, s, m) && (s != disk_size_ || m != disk_mtime_);
}

// PDF-Dateien bis zu dieser Größe werden beim Öffnen ganz in den Speicher gelesen. Das Dokument
// hängt dann nicht mehr an der Datei: Schreibt ein anderes Programm sie neu (LaTeX überschreibt
// an Ort und Stelle), bleiben Anzeige, Suche und „Speichern unter“ beim alten, vollständigen Stand.
static const int64_t kMaxInMemory = 128ll << 20;

static std::shared_ptr<const std::string> read_pdf(const std::string& path) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return nullptr;
    auto s = std::make_shared<std::string>();
    struct stat st;
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= kMaxInMemory;
    if (ok) {       // andere Formate (EPUB, CBZ …) gar nicht erst einlesen
        char head[1024];
        ssize_t h = ::pread(fd, head, sizeof head, 0);
        ok = h > 0 && std::string(head, (size_t)h).find("%PDF-") != std::string::npos;
    }
    if (ok) s->resize((size_t)st.st_size);
    size_t got = 0;
    while (ok && got < s->size()) {
        ssize_t n = ::read(fd, s->data() + got, s->size() - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    ::close(fd);
    if (!ok) return nullptr;
    s->resize(got);
    return s;
}

static fz_document* open_doc(fz_context* c, const std::string& path, const std::shared_ptr<const std::string>& bytes) {
    if (!bytes) return fz_open_document(c, path.c_str());
    fz_stream* s = fz_open_memory(c, (const unsigned char*)bytes->data(), bytes->size());
    fz_document* d = nullptr;
    fz_var(d);
    fz_try(c) d = fz_open_document_with_stream(c, ".pdf", s);
    fz_always(c) fz_drop_stream(c, s);
    fz_catch(c) fz_rethrow(c);
    return d;
}

static std::string caught(fz_context* c) {
    int code = 0;
    const char* m = fz_convert_error(c, &code);
    return m ? m : "unbekannter Fehler";
}

static Rect to_rect(fz_rect r, float ox = 0, float oy = 0) {
    return Rect{std::min(r.x0, r.x1) - ox, std::min(r.y0, r.y1) - oy,
                std::max(r.x0, r.x1) - ox, std::max(r.y0, r.y1) - oy};
}

// ------------------------------------------------------------------ PageData
PageData::~PageData() {
    if (list) fz_drop_display_list(ctx(), list);
}

bool Annot::markup() const {
    return type == PDF_ANNOT_HIGHLIGHT || type == PDF_ANNOT_UNDERLINE ||
           type == PDF_ANNOT_SQUIGGLY || type == PDF_ANNOT_STRIKE_OUT;
}

const Link* PageData::link_at(float x, float y) const {
    for (auto& l : links)
        if (l.r.contains(x, y)) return &l;
    return nullptr;
}

const Annot* PageData::annot_at(float x, float y) const {
    const Annot* best = nullptr;
    for (auto& a : annots) {
        bool hit = false;
        if (!a.quads.empty()) {
            for (auto& q : a.quads) hit = hit || q.contains(x, y);
        } else {
            hit = a.r.contains(x, y);
        }
        if (hit && (!best || a.r.w() * a.r.h() < best->r.w() * best->r.h())) best = &a;
    }
    return best;
}

// ------------------------------------------------------------------ Document
std::shared_ptr<Document> Document::open(const std::string& path, const std::string& password,
                                         std::string& err, bool& need_pw) {
    std::shared_ptr<Document> d(new Document);
    d->path = path;
    d->password = password;
    need_pw = false;
    fz_context* c = ctx();
    std::lock_guard<std::mutex> lk(d->mu_);
    if (!d->open_locked(c, err, need_pw)) return nullptr;
    d->measure(c);
    d->ver_.assign(d->n, 0);
    return d;
}

bool Document::open_locked(fz_context* c, std::string& err, bool& need_pw, std::shared_ptr<const std::string> given) {
    bool ok = true;
    char buf[512] = "";
    fz_var(ok);
    if (!given) note_disk();        // given: Inhalt aus dem Speicher (bearbeitete Seiten), nicht aus der Datei
    auto bytes = given ? given : read_pdf(path);
    fz_try(c) {
        doc_ = open_doc(c, path, bytes);
        if (fz_needs_password(c, doc_) && !fz_authenticate_password(c, doc_, password.c_str())) {
            need_pw = true;
            ok = false;
        } else {
            n = fz_count_pages(c, doc_);
            pdf_ = pdf_document_from_fz_document(c, doc_);
            is_pdf = pdf_ != nullptr;
            if (fz_lookup_metadata(c, doc_, FZ_META_INFO_TITLE, buf, sizeof buf) > 0) title = buf;
        }
    }
    fz_catch(c) {
        err = caught(c);
        ok = false;
    }
    if (!ok && doc_) {
        fz_drop_document(c, doc_);
        doc_ = nullptr;
        pdf_ = nullptr;
    }
    if (ok && n <= 0) {
        err = "Das Dokument enthält keine Seiten.";
        ok = false;
    }
    if (ok) bytes_.store(bytes);
    return ok;
}

void Document::measure(fz_context* c) {
    sizes.assign(n, Size{});
    for (int i = 0; i < n; i++) {
        fz_page* pg = nullptr;
        fz_var(pg);
        fz_try(c) {
            fz_rect r;
            if (pdf_) {     // schneller Weg: nur das Seitenobjekt, keine Ressourcen laden
                fz_rect mb;
                fz_matrix m;
                pdf_page_obj_transform(c, pdf_lookup_page_obj(c, pdf_, i), &mb, &m);
                r = fz_transform_rect(mb, m);
            } else {
                pg = fz_load_page(c, doc_, i);
                r = fz_bound_page(c, pg);
            }
            float w = fabsf(r.x1 - r.x0), h = fabsf(r.y1 - r.y0);
            if (w >= 1 && h >= 1 && std::isfinite(w) && std::isfinite(h)) sizes[i] = Size{w, h};
        }
        fz_always(c) fz_drop_page(c, pg);
        fz_catch(c) { caught(c); }
    }
}

Document::~Document() {
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        cache_.clear();
        lru_.clear();
    }
    if (doc_) fz_drop_document(ctx(), doc_);
}

uint32_t Document::version(int i) {
    std::lock_guard<std::mutex> lk(cache_mu_);
    return ver_[i];
}

void Document::invalidate(int page) {
    std::lock_guard<std::mutex> lk(cache_mu_);
    ver_[page]++;
    auto it = cache_.find(page);
    if (it != cache_.end()) {
        lru_.erase(it->second.second);
        cache_.erase(it);
    }
}

std::shared_ptr<PageData> Document::peek(int i) {
    std::lock_guard<std::mutex> lk(cache_mu_);
    auto it = cache_.find(i);
    if (it == cache_.end()) return nullptr;
    lru_.splice(lru_.begin(), lru_, it->second.second);
    return it->second.first;
}

std::shared_ptr<PageData> Document::page(int i) {
    if (i < 0 || i >= n) return nullptr;
    if (auto p = peek(i)) return p;
    std::lock_guard<std::mutex> lk(mu_);
    if (auto p = peek(i)) return p;         // inzwischen von einem anderen Thread gelesen
    fz_context* c = ctx();
    auto pd = std::make_shared<PageData>();
    PageData* d = pd.get();
    {
        std::lock_guard<std::mutex> lk2(cache_mu_);
        d->ver = ver_[i];
    }
    fz_page* pg = nullptr;
    fz_link* links = nullptr;
    fz_var(pg);
    fz_var(links);
    fz_try(c) {
        pg = fz_load_page(c, doc_, i);
        fz_rect b = fz_bound_page(c, pg);
        d->bounds = to_rect(b);
        float ox = d->bounds.x0, oy = d->bounds.y0;
        d->list = fz_new_display_list_from_page(c, pg);
        links = fz_load_links(c, pg);
        for (fz_link* l = links; l; l = l->next) {
            if (!l->uri) continue;
            Link k;
            k.r = to_rect(l->rect, ox, oy);
            k.uri = l->uri;
            k.external = fz_is_external_link(c, l->uri);
            if (!k.external) {
                fz_link_dest dest = fz_make_link_dest_none();
                fz_try(c) dest = fz_resolve_link_dest(c, doc_, l->uri);
                fz_catch(c) { caught(c); continue; }       // ein kaputtes Ziel soll nicht die übrigen Links kosten
                k.page = fz_page_number_from_location(c, doc_, dest.loc);
                switch (dest.type) {
                    case FZ_LINK_DEST_FIT_H: case FZ_LINK_DEST_FIT_BH: k.y = dest.y; break;
                    case FZ_LINK_DEST_FIT_V: case FZ_LINK_DEST_FIT_BV: k.x = dest.x; break;
                    case FZ_LINK_DEST_FIT_R: case FZ_LINK_DEST_XYZ: k.x = dest.x; k.y = dest.y; break;
                    default: break;
                }
                if (!std::isfinite(k.x)) k.x = NAN;
                if (!std::isfinite(k.y)) k.y = NAN;
            }
            d->links.push_back(std::move(k));
        }
        char buf[64] = "";
        fz_page_label(c, pg, buf, sizeof buf);
        d->label = buf;
        if (pdf_) {
            pdf_page* pp = pdf_page_from_fz_page(c, pg);
            for (pdf_annot* a = pdf_first_annot(c, pp); a; a = pdf_next_annot(c, a)) {
                Annot an;
                an.type = pdf_annot_type(c, a);
                if (an.type == PDF_ANNOT_POPUP || an.type == PDF_ANNOT_LINK) continue;
                an.num = pdf_to_num(c, pdf_annot_obj(c, a));
                an.r = to_rect(pdf_bound_annot(c, a), ox, oy);
                const char* t = pdf_annot_contents(c, a);
                if (t) an.text = t;
                if (pdf_annot_has_quad_points(c, a)) {
                    int nq = pdf_annot_quad_point_count(c, a);
                    for (int q = 0; q < nq; q++)
                        an.quads.push_back(to_rect(fz_rect_from_quad(pdf_annot_quad_point(c, a, q)), ox, oy));
                }
                d->annots.push_back(std::move(an));
            }
        }
    }
    fz_always(c) {
        fz_drop_link(c, links);
        fz_drop_page(c, pg);
    }
    fz_catch(c) {
        caught(c);
        if (d->bounds.w() < 1) d->bounds = Rect{0, 0, sizes[i].w, sizes[i].h};
    }
    std::lock_guard<std::mutex> lk2(cache_mu_);
    if (d->ver != ver_[i]) return pd;       // währenddessen geändert: nicht cachen
    lru_.push_front(i);
    cache_[i] = {pd, lru_.begin()};
    while (cache_.size() > 96) {
        cache_.erase(lru_.back());
        lru_.pop_back();
    }
    return pd;
}

static void flatten_outline(fz_context* c, fz_document* doc, fz_outline* o, int depth,
                            std::vector<OutlineItem>& out) {
    for (; o; o = o->next) {
        OutlineItem it;
        it.title = o->title ? o->title : "";
        it.page = o->page.page >= 0 ? fz_page_number_from_location(c, doc, o->page) : -1;
        it.y = std::isfinite(o->y) ? o->y : 0;
        it.depth = depth;
        out.push_back(std::move(it));
        if (o->down && depth < 32) flatten_outline(c, doc, o->down, depth + 1, out);
    }
}

std::vector<OutlineItem> Document::outline() {
    std::vector<OutlineItem> out;
    std::lock_guard<std::mutex> lk(mu_);
    fz_context* c = ctx();
    fz_outline* o = nullptr;
    fz_var(o);
    fz_try(c) {
        o = fz_load_outline(c, doc_);
        flatten_outline(c, doc_, o, 0, out);
    }
    fz_always(c) fz_drop_outline(c, o);
    fz_catch(c) { caught(c); }
    return out;
}

bool Document::image_at(int page_no, float x, float y, RawImage* outp) {
    RawImage dummy;
    RawImage& out = outp ? *outp : dummy;
    auto pd = page(page_no);
    if (!pd || !pd->list) return false;
    fz_context* c = ctx();
    fz_stext_page* st = nullptr;
    fz_pixmap* pix = nullptr;
    fz_pixmap* conv = nullptr;
    bool ok = false;
    fz_var(st); fz_var(pix); fz_var(conv); fz_var(ok);
    fz_try(c) {
        fz_stext_options o;
        fz_init_stext_options(c, &o);
        o.flags = FZ_STEXT_PRESERVE_IMAGES;
        st = fz_new_stext_page_from_display_list(c, pd->list, &o);
        fz_stext_block* best = nullptr;
        float best_area = 0;
        for (fz_stext_block* b = st->first_block; b; b = b->next) {
            if (b->type != FZ_STEXT_BLOCK_IMAGE) continue;
            Rect r = to_rect(b->bbox, pd->bounds.x0, pd->bounds.y0);
            if (!r.contains(x, y)) continue;
            float area = r.w() * r.h();
            if (!best || area < best_area) { best = b; best_area = area; out.r = r; }
        }
        if (best && !outp) ok = true;
        if (best && outp) {
            pix = fz_get_pixmap_from_image(c, best->u.i.image, nullptr, nullptr, nullptr, nullptr);
            fz_pixmap* src = pix;
            if (pix->colorspace && pix->colorspace != fz_device_rgb(c)) {
                conv = fz_convert_pixmap(c, pix, fz_device_rgb(c), nullptr, nullptr, fz_default_color_params, 1);
                src = conv;
            }
            int w = src->w, h = src->h, n = src->n;
            out.w = w;
            out.h = h;
            if (!src->colorspace) {                 // Maske: als Graustufen ausgeben
                out.alpha = false;
                out.data.resize(size_t(w) * h * 3);
                for (int yy = 0; yy < h; yy++)
                    for (int xx = 0; xx < w; xx++) {
                        unsigned char v = 255 - src->samples[size_t(yy) * src->stride + size_t(xx) * n + n - 1];
                        memset(&out.data[(size_t(yy) * w + xx) * 3], v, 3);
                    }
                ok = true;
            } else if (n == 3 || n == 4) {
                out.alpha = n == 4;
                out.data.resize(size_t(w) * h * n);
                for (int yy = 0; yy < h; yy++)
                    memcpy(&out.data[size_t(yy) * w * n], src->samples + size_t(yy) * src->stride, size_t(w) * n);
                ok = true;
            }
        }
    }
    fz_always(c) {
        fz_drop_pixmap(c, conv);
        fz_drop_pixmap(c, pix);
        fz_drop_stext_page(c, st);
    }
    fz_catch(c) {
        caught(c);
        ok = false;
    }
    return ok;
}

// ------------------------------------------------------------------ Anmerkungen
template <class F>
bool Document::edit(int page_no, std::string& err, F&& f) {
    bool ok = true;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!pdf_) {
            err = "Anmerkungen sind nur in PDF-Dateien möglich.";
            return false;
        }
        fz_context* c = ctx();
        pdf_page* pp = nullptr;
        fz_var(pp);
        fz_var(ok);
        fz_try(c) {
            pp = pdf_load_page(c, pdf_, page_no);
            if (!f(c, pp)) {
                err = "Die Anmerkung wurde in der Datei nicht gefunden.";
                ok = false;
            } else {
                pdf_update_page(c, pp);
            }
        }
        fz_always(c) fz_drop_page(c, (fz_page*)pp);
        fz_catch(c) {
            err = caught(c);
            ok = false;
        }
    }
    if (ok) {
        dirty = true;
        invalidate(page_no);
    }
    return ok;
}

static pdf_annot* find_annot(fz_context* c, pdf_page* pp, int num) {
    for (pdf_annot* a = pdf_first_annot(c, pp); a; a = pdf_next_annot(c, a))
        if (pdf_to_num(c, pdf_annot_obj(c, a)) == num) return a;
    return nullptr;
}

static void abandon_annot(fz_context* c, pdf_page* pp, pdf_annot* a) {
    fz_try(c) pdf_delete_annot(c, pp, a);
    fz_catch(c) { caught(c); }
    pdf_drop_annot(c, a);
}

bool Document::add_markup(int page_no, int type, const std::vector<Rect>& rects, const float rgb[3],
                          std::string& err) {
    std::vector<fz_quad> quads;
    for (auto& r : rects) {
        fz_quad q;
        q.ul = fz_make_point(r.x0, r.y0);
        q.ur = fz_make_point(r.x1, r.y0);
        q.ll = fz_make_point(r.x0, r.y1);
        q.lr = fz_make_point(r.x1, r.y1);
        quads.push_back(q);
    }
    if (quads.empty()) return true;
    const fz_quad* qv = quads.data();
    int nq = (int)quads.size();
    return edit(page_no, err, [=](fz_context* c, pdf_page* pp) {
        pdf_annot* a = pdf_create_annot(c, pp, (enum pdf_annot_type)type);
        fz_try(c) {
            pdf_set_annot_quad_points(c, a, nq, qv);
            pdf_set_annot_color(c, a, 3, rgb);
            pdf_update_annot(c, a);
        }
        fz_catch(c) {       // halb angelegt: wieder entfernen, sonst taucht sie später unfertig auf
            abandon_annot(c, pp, a);
            fz_rethrow(c);
        }
        pdf_drop_annot(c, a);
        return true;
    });
}

bool Document::add_note(int page_no, float x, float y, const std::string& text, std::string& err) {
    const char* t = text.c_str();
    return edit(page_no, err, [=](fz_context* c, pdf_page* pp) {
        pdf_annot* a = pdf_create_annot(c, pp, PDF_ANNOT_TEXT);
        fz_try(c) {
            static const float yellow[3] = {1.0f, 0.85f, 0.3f};
            pdf_set_annot_rect(c, a, fz_make_rect(x, y, x + 20, y + 20));
            pdf_set_annot_icon_name(c, a, "Note");
            pdf_set_annot_color(c, a, 3, yellow);
            pdf_set_annot_contents(c, a, t);
            pdf_update_annot(c, a);
        }
        fz_catch(c) {       // halb angelegt: wieder entfernen, sonst taucht sie später unfertig auf
            abandon_annot(c, pp, a);
            fz_rethrow(c);
        }
        pdf_drop_annot(c, a);
        return true;
    });
}

bool Document::set_annot_text(int page_no, int num, const std::string& text, std::string& err) {
    const char* t = text.c_str();
    return edit(page_no, err, [=](fz_context* c, pdf_page* pp) {
        pdf_annot* a = find_annot(c, pp, num);
        if (!a) return false;
        pdf_set_annot_contents(c, a, t);
        pdf_update_annot(c, a);
        return true;
    });
}

bool Document::delete_annot(int page_no, int num, std::string& err) {
    return edit(page_no, err, [=](fz_context* c, pdf_page* pp) {
        pdf_annot* a = find_annot(c, pp, num);
        if (!a) return false;
        pdf_delete_annot(c, pp, a);
        return true;
    });
}

// Schreibt den Inhalt von src über dest, ohne die Datei zu ersetzen (kein Umbenennen). Die Datei
// wird erst am Ende auf die neue Länge gekürzt: bei inkrementellem Speichern bleiben die
// vorhandenen Bytes dadurch durchgehend gültig, es kommt nur hinten etwas dazu.
static bool overwrite_in_place(const std::string& src, const std::string& dest, std::string& err) {
    int in = ::open(src.c_str(), O_RDONLY | O_CLOEXEC);
    int out = in < 0 ? -1 : ::open(dest.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    bool ok = in >= 0 && out >= 0;
    std::vector<char> buf(1 << 16);
    off_t total = 0;
    while (ok) {
        ssize_t n = ::read(in, buf.data(), buf.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) ok = false;
        if (n <= 0) break;
        for (ssize_t off = 0; ok && off < n;) {
            ssize_t w = ::write(out, buf.data() + off, (size_t)(n - off));
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) ok = false;
            else off += w;
        }
        total += n;
    }
    if (ok && ::ftruncate(out, total) != 0) ok = false;
    if (ok && ::fsync(out) != 0 && errno != EINVAL && errno != ENOSYS) ok = false;
    if (!ok) err = g_strerror(errno);
    if (in >= 0) ::close(in);
    if (out >= 0 && ::close(out) != 0 && ok) {
        err = g_strerror(errno);
        ok = false;
    }
    return ok;
}

// Eigener Name je Speichervorgang: mehrere Fenster speichern gleichzeitig, und die Kopie, auf die
// eine Fehlermeldung verweist, darf das nächste Speichern nicht überschreiben.
static std::string cache_tmp() {
    static std::atomic<int> serial{0};
    std::string dir = std::string(g_get_user_cache_dir()) + "/boars-view";
    g_mkdir_with_parents(dir.c_str(), 0700);
    return dir + "/speichern-" + std::to_string((long)getpid()) + "-" + std::to_string(++serial) + ".pdf";
}

// Lässt sich die geschriebene Datei öffnen und hat sie alle Seiten? Erst dann ersetzt sie etwas.
static bool valid_pdf(fz_context* c, const std::string& file, const std::string& password, int pages) {
    fz_document* d = nullptr;
    bool ok = false;
    fz_var(d); fz_var(ok);
    fz_try(c) {
        d = fz_open_document(c, file.c_str());
        if (fz_needs_password(c, d)) fz_authenticate_password(c, d, password.c_str());
        ok = fz_count_pages(c, d) == pages;
    }
    fz_always(c) fz_drop_document(c, d);
    fz_catch(c) { caught(c); ok = false; }
    return ok;
}

static void sync_file(const std::string& file) {
    int fd = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

bool Document::save(const std::string& target, std::string& err) {
    namespace fs = std::filesystem;
    std::lock_guard<std::mutex> lk(mu_);
    if (!pdf_) {
        err = "Nur PDF-Dateien können gespeichert werden.";
        return false;
    }
    std::string dest = target.empty() ? path : target;
    std::error_code ec;
    // Einer Verknüpfung folgen: ersetzt wird die Datei, auf die sie zeigt, nicht die Verknüpfung.
    if (fs::is_symlink(dest, ec)) {
        fs::path real = fs::canonical(dest, ec);
        if (!ec) dest = real.string();
    }
    bool same = target.empty() || dest == path || fs::equivalent(dest, path, ec);
    // Hat ein anderes Programm die Datei inzwischen neu geschrieben (etwa ein LaTeX-Lauf), passen
    // unsere Änderungen nicht mehr zu ihrem Inhalt: Anhängen ergäbe eine kaputte Datei.
    bool changed = disk_changed();
    auto bytes = bytes_.load();
    if (changed && same) {
        err = "Die Datei wurde inzwischen von einem anderen Programm geändert. Die Anmerkungen lassen sich "
              "mit „Speichern unter …“ in eine andere Datei sichern.";
        return false;
    }
    if (changed && !bytes) {    // zu groß für den Speicher: gelesen würde aus der geänderten Datei
        err = "Die Datei wurde inzwischen von einem anderen Programm geändert und ist zu groß, um ihren "
              "geöffneten Stand zu sichern.";
        return false;
    }

    // Normalfall: in eine Datei daneben schreiben und sie dann umbenennen (die Datei ist nie halb
    // geschrieben). Lässt sich daneben nichts anlegen – etwa wenn eine Flatpak-Sandbox über das
    // Dokumenten-Portal nur diese eine Datei sieht –, wird in den Cache-Ordner geschrieben und
    // der Inhalt anschließend über die Datei kopiert.
    std::string tmp = dest + ".boarsview-tmp";
    bool beside = true;
    if (fs::is_regular_file(tmp, ec)) fs::remove(tmp, ec);     // Rest eines abgebrochenen Speicherns
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
        ::close(fd);
    } else {
        beside = false;
        tmp = cache_tmp();
    }

    fz_context* c = ctx();
    bool ok = true;
    fz_var(ok);
    pdf_write_options opts = pdf_default_write_options;
    opts.do_encrypt = PDF_ENCRYPT_KEEP;
    // Die eigene Datei wird wenn möglich nur ergänzt (inkrementell): schnell, und der ursprüngliche
    // Inhalt bleibt Byte für Byte erhalten. Danach muss das Dokument frisch geöffnet werden – MuPDF
    // rechnet sonst mit einer Datei, die es so nicht gibt, und das nächste inkrementelle Speichern
    // ergäbe eine kaputte Datei. Kopien (Speichern unter, Druckvorlage) werden deshalb immer
    // vollständig geschrieben, ebenso alles nach einem misslungenen Neuöffnen (stale_).
    if (same && !stale_ && pdf_can_be_saved_incrementally(c, pdf_)) {
        ec.clear();
        if (bytes) {
            if (!g_file_set_contents(tmp.c_str(), bytes->data(), (gssize)bytes->size(), nullptr))
                ec = std::make_error_code(std::errc::io_error);
        } else {
            fs::copy_file(path, tmp, fs::copy_options::overwrite_existing, ec);
        }
        if (ec) {
            err = ec.message();
            fs::remove(tmp, ec);
            return false;
        }
        opts.do_incremental = 1;
        stale_ = true;      // gilt, bis unten neu geöffnet ist
    }
    fz_try(c) pdf_save_document(c, pdf_, tmp.c_str(), &opts);
    fz_catch(c) {
        err = caught(c);
        ok = false;
    }
    if (ok && !valid_pdf(c, tmp, password, n)) {
        err = "Die geschriebene Datei ließ sich nicht wieder lesen; die vorhandene Datei bleibt unverändert.";
        ok = false;
    }
    if (!ok) {
        fs::remove(tmp, ec);
        return false;
    }
    sync_file(tmp);
    bool replaced = false;
    if (beside) {
        auto st = fs::status(dest, ec);
        if (!ec && fs::exists(st)) fs::permissions(tmp, st.permissions(), ec);
        else fs::permissions(tmp, fs::perms(0644), ec);
        // Mehrere Namen für dieselbe Datei (harte Verknüpfung): Umbenennen träfe nur einen davon
        bool linked = !ec && fs::exists(st) && fs::hard_link_count(dest, ec) > 1;
        if (!linked) {
            fs::rename(tmp, dest, ec);
            replaced = !ec;
        }
    }
    if (!replaced) {            // den Inhalt über die Datei kopieren
        if (!overwrite_in_place(tmp, dest, err)) {
            // die Zieldatei kann jetzt unvollständig sein: die vollständige Fassung behalten
            err += "\nEine vollständige Kopie liegt in " + tmp;
            return false;
        }
        fs::remove(tmp, ec);
    }
    if (same) {     // frisch öffnen: das Dokument liest ab jetzt aus der neuen Datei
        fz_document* old = doc_;
        auto old_bytes = bytes;     // lebt, bis das alte Dokument freigegeben ist
        int old_n = n;
        doc_ = nullptr;
        pdf_ = nullptr;
        bool need_pw = false;
        std::string e2;
        if (open_locked(c, e2, need_pw) && n == old_n) {
            fz_drop_document(c, old);
            stale_ = false;
        } else {            // sollte nicht vorkommen; mit dem alten Stand weiterarbeiten (stale_ bleibt)
            if (doc_) fz_drop_document(c, doc_);
            doc_ = old;
            pdf_ = pdf_document_from_fz_document(c, doc_);
            n = old_n;
            bytes_.store(old_bytes);
            stale_ = true;
        }
        dirty = false;
    }
    return true;
}

// ------------------------------------------------------------------ Seiten bearbeiten
// Gearbeitet wird auf einer Kopie: der jetzige Stand wird in den Speicher geschrieben, dort als
// eigenes Dokument geöffnet, geändert und wieder geschrieben. Daraus entsteht ein neues Document.
// So bleibt dieses hier bei jedem Fehler unversehrt, und Anzeige, Suche und Speichern arbeiten
// danach mit einem gewöhnlichen, in sich stimmigen PDF.
fz_buffer* Document::snapshot(fz_context* c) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!pdf_) fz_throw(c, FZ_ERROR_ARGUMENT, "Nur PDF-Dateien lassen sich bearbeiten.");
    auto bytes = bytes_.load();
    if (bytes && !dirty && !stale_) return fz_new_buffer_from_copied_data(c, (const unsigned char*)bytes->data(), bytes->size());
    fz_buffer* buf = fz_new_buffer(c, 1 << 20);
    fz_output* out = nullptr;
    fz_var(out);
    fz_try(c) {
        out = fz_new_output_with_buffer(c, buf);
        pdf_write_options opts = pdf_default_write_options;
        opts.do_encrypt = PDF_ENCRYPT_KEEP;
        pdf_write_document(c, pdf_, out, &opts);
        fz_close_output(c, out);
    }
    fz_always(c) fz_drop_output(c, out);
    fz_catch(c) {
        fz_drop_buffer(c, buf);
        fz_rethrow(c);
    }
    return buf;
}

static pdf_document* open_work(fz_context* c, fz_buffer* buf, const std::string& password) {
    fz_stream* s = fz_open_buffer(c, buf);
    pdf_document* d = nullptr;
    fz_var(d);
    fz_try(c) {
        d = pdf_open_document_with_stream(c, s);
        if (pdf_needs_password(c, d) && !pdf_authenticate_password(c, d, password.c_str()))
            fz_throw(c, FZ_ERROR_ARGUMENT, "Das Passwort passt nicht.");
    }
    fz_always(c) fz_drop_stream(c, s);
    fz_catch(c) {
        pdf_drop_document(c, d);
        fz_rethrow(c);
    }
    return d;
}

// Ein Bild als neue Seite: so groß wie das Bild, höchstens aber A4 (Fotos haben oft keine
// brauchbare Auflösungsangabe und wären sonst meterbreit).
static void insert_image(fz_context* c, pdf_document* d, int at, const std::string& file) {
    fz_image* img = nullptr;
    pdf_obj* ref = nullptr;
    pdf_obj* res = nullptr;
    pdf_obj* page = nullptr;
    fz_buffer* content = nullptr;
    fz_var(img); fz_var(ref); fz_var(res); fz_var(page); fz_var(content);
    fz_try(c) {
        img = fz_new_image_from_file(c, file.c_str());
        int xres = 0, yres = 0;
        fz_image_resolution(img, &xres, &yres);
        if (xres < 30 || yres < 30) xres = yres = 96;
        float w = img->w * 72.0f / xres, h = img->h * 72.0f / yres;
        bool wide = w > h;
        float k = std::min({1.0f, (wide ? 842.0f : 595.0f) / w, (wide ? 595.0f : 842.0f) / h});
        w *= k;
        h *= k;
        // Hochkant aufgenommene Fotos tragen die Drehung nur als Vermerk (Exif)
        int rotate = 0;
        switch (fz_image_orientation(c, img)) {
            case 2: rotate = 270; break;
            case 3: rotate = 180; break;
            case 4: rotate = 90; break;
        }
        ref = pdf_add_image(c, d, img);
        res = pdf_new_dict(c, d, 1);
        pdf_obj* xo = pdf_dict_put_dict(c, res, PDF_NAME(XObject), 1);
        pdf_dict_puts(c, xo, "Im0", ref);
        char cmd[128];
        g_ascii_formatd(cmd, sizeof cmd, "%.3f", w);
        std::string cs = std::string("q ") + cmd + " 0 0 ";
        g_ascii_formatd(cmd, sizeof cmd, "%.3f", h);
        cs += std::string(cmd) + " 0 0 cm /Im0 Do Q\n";
        content = fz_new_buffer_from_copied_data(c, (const unsigned char*)cs.data(), cs.size());
        page = pdf_add_page(c, d, fz_make_rect(0, 0, w, h), rotate, res, content);
        pdf_insert_page(c, d, at, page);
    }
    fz_always(c) {
        fz_drop_image(c, img);
        pdf_drop_obj(c, ref);
        pdf_drop_obj(c, res);
        pdf_drop_obj(c, page);
        fz_drop_buffer(c, content);
    }
    fz_catch(c) fz_rethrow(c);
}

static bool looks_like_pdf(const std::string& file) {
    char head[1024] = "";
    int fd = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t h = ::read(fd, head, sizeof head);
    ::close(fd);
    return h > 0 && std::string(head, (size_t)h).find("%PDF-") != std::string::npos;
}

static void apply_op(fz_context* c, pdf_document* d, const PageOp& op, int* inserted) {
    int n = pdf_count_pages(c, d);
    switch (op.kind) {
        case PageOp::Rotate:
            for (int p : op.pages) {
                if (p < 0 || p >= n) continue;
                pdf_obj* obj = pdf_lookup_page_obj(c, d, p);
                int r = pdf_to_int(c, pdf_dict_get_inheritable(c, obj, PDF_NAME(Rotate)));
                pdf_dict_put_int(c, obj, PDF_NAME(Rotate), ((r + op.degrees) % 360 + 360) % 360);
            }
            break;
        case PageOp::Arrange: {
            std::vector<int> order;
            for (int p : op.pages)
                if (p >= 0 && p < n) order.push_back(p);
            if (order.empty()) fz_throw(c, FZ_ERROR_ARGUMENT, "Ein Dokument braucht mindestens eine Seite.");
            // Die Struktur für Vorlesehilfen verweist auf Seiten; fallen welche weg, passt sie nicht mehr
            bool all = (int)order.size() == n;
            pdf_rearrange_pages(c, d, (int)order.size(), order.data(), all ? PDF_CLEAN_STRUCTURE_KEEP : PDF_CLEAN_STRUCTURE_DROP);
            break;
        }
        case PageOp::Insert: {
            int at = std::clamp(op.at, 0, n), added = 0;
            for (auto& file : op.files) {
                if (!looks_like_pdf(file)) {
                    fz_try(c) insert_image(c, d, at + added, file);
                    fz_catch(c) {
                        caught(c);
                        char* base = g_path_get_basename(file.c_str());
                        std::string name = base;
                        g_free(base);
                        fz_throw(c, FZ_ERROR_FORMAT, "„%s“ ist weder eine PDF-Datei noch ein lesbares Bild (PNG, JPEG, GIF, TIFF, BMP).", name.c_str());
                    }
                    added++;
                    continue;
                }
                pdf_document* src = nullptr;
                pdf_graft_map* map = nullptr;
                fz_var(src); fz_var(map);
                fz_try(c) {
                    src = pdf_open_document(c, file.c_str());
                    if (pdf_needs_password(c, src) && !pdf_authenticate_password(c, src, ""))
                        fz_throw(c, FZ_ERROR_ARGUMENT, "Die Datei ist passwortgeschützt.");
                    map = pdf_new_graft_map(c, d);
                    int sn = pdf_count_pages(c, src);
                    for (int i = 0; i < sn; i++) pdf_graft_mapped_page(c, map, at + added + i, src, i);
                    added += sn;
                }
                fz_always(c) {
                    pdf_drop_graft_map(c, map);
                    pdf_drop_document(c, src);
                }
                fz_catch(c) fz_rethrow(c);
            }
            if (inserted) *inserted = added;
            break;
        }
    }
}

std::shared_ptr<const std::string> Document::rebuild(const PageOp& op, std::string& err, int* inserted) {
    fz_context* c = ctx();
    fz_buffer* in = nullptr;
    fz_buffer* outbuf = nullptr;
    fz_output* out = nullptr;
    pdf_document* work = nullptr;
    std::shared_ptr<std::string> result;
    fz_var(in); fz_var(outbuf); fz_var(out); fz_var(work);
    fz_try(c) {
        in = snapshot(c);
        work = open_work(c, in, password);
        apply_op(c, work, op, inserted);
        outbuf = fz_new_buffer(c, 1 << 20);
        out = fz_new_output_with_buffer(c, outbuf);
        pdf_write_options opts = pdf_default_write_options;
        opts.do_encrypt = PDF_ENCRYPT_KEEP;
        opts.do_garbage = 1;        // was zu gelöschten Seiten gehörte, nicht mitschleppen
        pdf_write_document(c, work, out, &opts);
        fz_close_output(c, out);
        unsigned char* data = nullptr;
        size_t len = fz_buffer_storage(c, outbuf, &data);
        result = std::make_shared<std::string>((const char*)data, len);
    }
    fz_always(c) {
        fz_drop_output(c, out);
        pdf_drop_document(c, work);
        fz_drop_buffer(c, outbuf);
        fz_drop_buffer(c, in);
    }
    fz_catch(c) {
        err = caught(c);
        result.reset();
    }
    return result;
}

std::shared_ptr<Document> Document::with_pages(const PageOp& op, std::string& err, int* inserted) {
    if (inserted) *inserted = 0;
    auto bytes = rebuild(op, err, inserted);
    if (!bytes) return nullptr;
    std::shared_ptr<Document> d(new Document);
    d->path = path;
    d->password = password;
    d->disk_size_ = disk_size_;     // die Datei auf der Platte ist dieselbe wie bisher
    d->disk_mtime_ = disk_mtime_;
    bool need_pw = false;
    fz_context* c = ctx();
    std::lock_guard<std::mutex> lk(d->mu_);
    if (!d->open_locked(c, err, need_pw, bytes)) {
        if (err.empty()) err = "Das geänderte Dokument ließ sich nicht öffnen.";
        return nullptr;
    }
    d->measure(c);
    d->ver_.assign(d->n, 0);
    d->dirty = true;
    return d;
}

bool Document::export_pages(const std::vector<int>& pages, const std::string& target, std::string& err) {
    PageOp op;
    op.kind = PageOp::Arrange;
    op.pages = pages;
    auto bytes = rebuild(op, err, nullptr);
    if (!bytes) return false;
    if (g_file_set_contents(target.c_str(), bytes->data(), (gssize)bytes->size(), nullptr)) return true;
    // Über das Datei-Portal gibt es nur die eine Datei, keinen Platz für eine Hilfsdatei daneben
    std::string tmp = cache_tmp();
    GError* ge = nullptr;
    if (!g_file_set_contents(tmp.c_str(), bytes->data(), (gssize)bytes->size(), &ge)) {
        err = ge ? ge->message : "Schreiben fehlgeschlagen";
        g_clear_error(&ge);
        return false;
    }
    bool ok = overwrite_in_place(tmp, target, err);
    ::unlink(tmp.c_str());
    return ok;
}

// ------------------------------------------------------------------ Rendern
unsigned char* render_tile(const PageData& pd, double dpp, int x, int y, int w, int h, bool invert,
                           fz_cookie* cookie) {
    if (!pd.list || w <= 0 || h <= 0) return nullptr;
    unsigned char* buf = (unsigned char*)malloc(size_t(w) * h * 3);
    if (!buf) return nullptr;
    fz_context* c = ctx();
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;
    bool ok = true;
    fz_var(pix); fz_var(dev); fz_var(ok);
    fz_irect bb = fz_make_irect(x, y, x + w, y + h);
    fz_matrix m = fz_pre_translate(fz_scale((float)dpp, (float)dpp), -pd.bounds.x0, -pd.bounds.y0);
    fz_try(c) {
        pix = fz_new_pixmap_with_bbox_and_data(c, fz_device_rgb(c), bb, nullptr, 0, buf);
        fz_clear_pixmap_with_value(c, pix, 255);
        dev = fz_new_draw_device(c, fz_identity, pix);
        fz_run_display_list(c, pd.list, dev, m, fz_rect_from_irect(bb), cookie);
        fz_close_device(c, dev);
    }
    fz_always(c) {
        fz_drop_device(c, dev);
        fz_drop_pixmap(c, pix);
    }
    fz_catch(c) {
        caught(c);
        ok = false;
    }
    if (cookie && cookie->abort) {      // abgebrochen: das halbe Bild will niemand
        free(buf);
        return nullptr;
    }
    if (!ok) {
        memset(buf, invert ? 0x1e : 0xff, size_t(w) * h * 3);
    } else if (invert) {
        // Dunkle Seiten: Helligkeit umkehren (der Farbton bleibt) und auf ein weiches Dunkelgrau
        // stauchen – in einem Durchgang, mit Abkürzung für die vielen unbunten Pixel.
        static const auto lut = [] {
            std::array<unsigned char, 256> t{};
            for (int v = 0; v < 256; v++) t[v] = (unsigned char)(0x1e + v * (0xe8 - 0x1e) / 255);
            return t;
        }();
        unsigned char* p = buf;
        unsigned char* end = buf + size_t(w) * h * 3;
        for (; p < end; p += 3) {
            int r = p[0], g = p[1], b = p[2];
            if (r == g && g == b) {
                p[0] = p[1] = p[2] = lut[255 - r];
            } else {
                int dl = 255 - 2 * ((77 * r + 150 * g + 29 * b + 128) >> 8);
                p[0] = lut[std::clamp(r + dl, 0, 255)];
                p[1] = lut[std::clamp(g + dl, 0, 255)];
                p[2] = lut[std::clamp(b + dl, 0, 255)];
            }
        }
    }
    return buf;
}

// ------------------------------------------------------------------ Text für den Index
TextSource::TextSource(const std::string& path, const std::string& password, std::shared_ptr<const std::string> bytes)
    : bytes_(std::move(bytes)) {
    fz_context* c = ctx();
    fz_try(c) {
        doc_ = open_doc(c, path, bytes_);
        if (fz_needs_password(c, doc_) && !fz_authenticate_password(c, doc_, password.c_str())) {
            fz_drop_document(c, doc_);
            doc_ = nullptr;
        }
    }
    fz_catch(c) {
        caught(c);
        doc_ = nullptr;
    }
}

TextSource::~TextSource() {
    for (fz_font* f : kept_fonts_) fz_drop_font(ctx(), f);
    if (doc_) fz_drop_document(ctx(), doc_);
}

// Große Operatoren aus TeX-Schriften (CMEX, LMEX) haben oft keine Unicode-Zuordnung; der
// Zeichencode verrät sie (Textgröße/abgesetzte Größe).
static char32_t tex_extension_char(const std::string& font, int code) {
    size_t p = font.find("MEX");
    bool ex = (p != std::string::npos && p + 3 < font.size() && isdigit((unsigned char)font[p + 3])) ||
              font.find("EXTENSION") != std::string::npos;
    if (!ex) return 0xfffd;
    // Klammern in den Größen \big … \Bigg und die mitwachsenden von \left/\right
    static const char32_t delim[] = {
        '(', ')', '[', ']', 0x230a, 0x230b, 0x2308, 0x2309, '{', '}', 0x27e8, 0x27e9, '|', 0x2016, '/', '\\',
        '(', ')', '(', ')', '[', ']', 0x230a, 0x230b, 0x2308, 0x2309, '{', '}', 0x27e8, 0x27e9, '/', '\\',
        '(', ')', '[', ']', 0x230a, 0x230b, 0x2308, 0x2309, '{', '}', 0x27e8, 0x27e9, '/', '\\', '/', '\\'};
    if (code >= 0 && code < 0x30) return delim[code];
    switch (code) {
        case 0x44: return 0x27e8;
        case 0x45: return 0x27e9;
        case 0x62: case 0x63: case 0x64: return 0x2c6;      // breites Dach: freistehender Akzent
        case 0x65: case 0x66: case 0x67: return 0x2dc;      // breite Tilde
        case 0x68: return '[';
        case 0x69: return ']';
        case 0x6a: return 0x230a;
        case 0x6b: return 0x230b;
        case 0x6c: return 0x2308;
        case 0x6d: return 0x2309;
        case 0x6e: return '{';
        case 0x6f: return '}';
        case 0x50: case 0x58: return 0x2211;    // ∑
        case 0x51: case 0x59: return 0x220f;    // ∏
        case 0x52: case 0x5a: return 0x222b;    // ∫
        case 0x48: case 0x49: return 0x222e;    // ∮
        case 0x53: case 0x5b: return 0x22c3;    // ⋃
        case 0x54: case 0x5c: return 0x22c2;    // ⋂
        case 0x55: case 0x5d: return 0x2a04;    // ⨄
        case 0x56: case 0x5e: return 0x22c0;    // ⋀
        case 0x57: case 0x5f: return 0x22c1;    // ⋁
        case 0x4c: case 0x4d: return 0x2a01;    // ⨁
        case 0x4e: case 0x4f: return 0x2a02;    // ⨂
        case 0x4a: case 0x4b: return 0x2a00;    // ⨀
        case 0x46: case 0x47: return 0x2a06;    // ⨆
        case 0x60: case 0x61: return 0x2210;    // ∐
        case 0x70: case 0x71: case 0x72: case 0x73: return 0x221a;  // √
    }
    return 0xfffd;
}

// Zeichen ohne Unicode-Zuordnung (typisch: große Operatoren aus TeX-Schriften wie CMEX, EUEX)
// haben im eingebetteten Zeichensatz trotzdem sprechende Namen: "integraldisplay",
// "summationtext", "uni222B" ... Daraus wird das Unicode-Zeichen bestimmt.
static char32_t char_from_glyph_name(const char* raw) {
    std::string n = raw ? raw : "";
    size_t dot = n.find('.');
    if (dot != std::string::npos && dot > 0) n.resize(dot);
    if (n.size() >= 7 && n.compare(0, 3, "uni") == 0) {
        char* end = nullptr;
        unsigned long v = strtoul(n.substr(3, 4).c_str(), &end, 16);
        if (end && !*end && v) return (char32_t)v;
    }
    if (n.size() >= 5 && n[0] == 'u' && isxdigit((unsigned char)n[1])) {
        char* end = nullptr;
        unsigned long v = strtoul(n.c_str() + 1, &end, 16);
        if (end && !*end && v && v < 0x110000) return (char32_t)v;
    }
    for (const char* suf : {"display", "text", "Bigg", "bigg", "Big", "big", "vertex", "bt", "op"})
        if (n.size() > strlen(suf) && n.compare(n.size() - strlen(suf), std::string::npos, suf) == 0) {
            n.resize(n.size() - strlen(suf));
            break;
        }
    static const std::unordered_map<std::string, char32_t> t = {
        {"integral", 0x222b}, {"int", 0x222b}, {"contintegral", 0x222e}, {"oint", 0x222e},
        {"iint", 0x222c}, {"dblintegral", 0x222c}, {"iiint", 0x222d}, {"oiint", 0x222f},
        {"summation", 0x2211}, {"sum", 0x2211}, {"product", 0x220f}, {"prod", 0x220f},
        {"coproduct", 0x2210}, {"coprod", 0x2210}, {"union", 0x22c3}, {"bigcup", 0x22c3},
        {"intersection", 0x22c2}, {"bigcap", 0x22c2}, {"unionmulti", 0x2a04}, {"unionsq", 0x2a06},
        {"logicaland", 0x22c0}, {"bigwedge", 0x22c0}, {"logicalor", 0x22c1}, {"bigvee", 0x22c1},
        {"circleplus", 0x2a01}, {"bigoplus", 0x2a01}, {"circlemultiply", 0x2a02}, {"bigotimes", 0x2a02},
        {"circledot", 0x2a00}, {"bigodot", 0x2a00}, {"radical", 0x221a}, {"sqrt", 0x221a},
        {"parenleft", '('}, {"parenright", ')'}, {"bracketleft", '['}, {"bracketright", ']'},
        {"braceleft", '{'}, {"braceright", '}'}, {"angbracketleft", 0x27e8}, {"angbracketright", 0x27e9},
        {"floorleft", 0x230a}, {"floorright", 0x230b}, {"ceilingleft", 0x2308}, {"ceilingright", 0x2309},
        {"slash", '/'}, {"backslash", '\\'}, {"vextendsingle", '|'}, {"vextenddouble", 0x2016},
        {"hatwide", 0x2c6}, {"hatwider", 0x2c6}, {"hatwidest", 0x2c6},
        {"tildewide", 0x2dc}, {"tildewider", 0x2dc}, {"tildewidest", 0x2dc},
        // Bausteine, aus denen TeX Pfeile zusammensetzt (\mapsto = Strich + →); prepare() fügt sie zusammen
        {"mapsto", PIECE_MAPSTO}, {"mapstochar", PIECE_MAPSTO}, {"lhook", PIECE_LHOOK}, {"rhook", PIECE_RHOOK},
        {"arrowhookleft", PIECE_LHOOK}, {"arrowhookright", PIECE_RHOOK},
    };
    auto it = t.find(n);
    return it == t.end() ? 0 : it->second;
}

struct TextSource::FontNames {
    std::unordered_map<int, char32_t> by_code;
};

std::shared_ptr<PageText> TextSource::extract(int page_no) {
    fz_context* c = ctx();
    auto pt = std::make_shared<PageText>();
    PageText* t = pt.get();
    fz_page* pg = nullptr;
    fz_stext_page* st = nullptr;
    bool ok = true;
    std::unordered_map<fz_font*, uint16_t> font_ids;
    fz_var(pg); fz_var(st); fz_var(ok);
    // Glyphenname zu einem Zeichencode; die Schriften der Seite werden erst geladen, wenn die
    // Seite überhaupt Zeichen ohne Unicode enthält.
    bool fonts_loaded = false;
    auto named = [&](fz_font* font, int code) -> char32_t {
        if (!font) return 0;
        if (!fonts_loaded) {
            fonts_loaded = true;
            pdf_document* pdf = pdf_document_from_fz_document(c, doc_);
            if (pdf && pg) {
                fz_try(c) {
                    pdf_page* pp = pdf_page_from_fz_page(c, pg);
                    pdf_obj* fonts = pp ? pdf_dict_get(c, pdf_page_resources(c, pp), PDF_NAME(Font)) : nullptr;
                    int nf = fonts ? pdf_dict_len(c, fonts) : 0;
                    for (int i = 0; i < nf; i++) {
                        pdf_font_desc* fd = pdf_load_font(c, pdf, nullptr, pdf_dict_get_val(c, fonts, i));
                        if (fd && fd->font && !font_names_.count(fd->font)) {
                            auto fn = std::make_shared<FontNames>();
                            for (int code2 = 0; code2 < 256; code2++) {
                                int gid = pdf_font_cid_to_gid(c, fd, code2);
                                char name[64] = "";
                                if (gid > 0) fz_get_glyph_name(c, fd->font, gid, name, sizeof name);
                                if (char32_t u = char_from_glyph_name(name)) fn->by_code[code2] = u;
                            }
                            font_names_[fd->font] = fn;
                            fz_keep_font(c, fd->font);      // hält den Zeiger als Schlüssel gültig
                            kept_fonts_.push_back(fd->font);
                        }
                        pdf_drop_font(c, fd);
                    }
                }
                fz_catch(c) caught(c);
            }
        }
        auto it = font_names_.find(font);
        if (it == font_names_.end()) return 0;
        auto jt = it->second->by_code.find(code);
        return jt == it->second->by_code.end() ? 0 : jt->second;
    };
    fz_try(c) {
        pg = fz_load_page(c, doc_, page_no);
        fz_rect b = fz_bound_page(c, pg);
        float ox = std::min(b.x0, b.x1), oy = std::min(b.y0, b.y1);
        int coarse = Glyph::coarse_for(std::max(fabsf(b.x1 - b.x0), fabsf(b.y1 - b.y0)));
        fz_stext_options o;
        fz_init_stext_options(c, &o);
        o.flags = FZ_STEXT_USE_CID_FOR_UNKNOWN_UNICODE | FZ_STEXT_COLLECT_VECTORS;
        st = fz_new_stext_page_from_page(c, pg, &o);
        for (fz_stext_block* blk = st->first_block; blk; blk = blk->next) {
            if (blk->type == FZ_STEXT_BLOCK_VECTOR) {       // Bruchstriche: dünn und waagerecht
                Rect r = to_rect(blk->bbox, ox, oy);
                if (r.h() < 1.5f && r.w() > 2.5f && r.w() < 400 && t->rules.size() < 4000) t->rules.push_back(r);
                continue;
            }
            if (blk->type != FZ_STEXT_BLOCK_TEXT) continue;
            for (fz_stext_line* ln = blk->u.t.first_line; ln; ln = ln->next) {
                TextLine tl;
                tl.first = (uint32_t)t->g.size();
                uint16_t line_no = (uint16_t)std::min<size_t>(t->lines.size(), 65535);
                Rect lb{1e9f, 1e9f, -1e9f, -1e9f};
                for (fz_stext_char* ch = ln->first_char; ch; ch = ch->next) {
                    Glyph g;
                    fz_rect r = fz_rect_from_quad(ch->quad);
                    g.place(r.x0 - ox, r.y0 - oy, r.x1 - ox, r.y1 - oy, ch->origin.y - oy, ch->size, coarse);
                    g.c = (char32_t)ch->c;
                    g.line = line_no;
                    auto it = font_ids.find(ch->font);
                    if (it == font_ids.end()) {
                        std::string name = ch->font ? fz_font_name(c, ch->font) : "";
                        for (auto& cc : name) cc = (char)toupper((unsigned char)cc);
                        it = font_ids.emplace(ch->font, (uint16_t)t->fonts.size()).first;
                        t->fonts.push_back(std::move(name));
                    }
                    g.font = it->second;
                    if (ch->flags & FZ_STEXT_UNICODE_IS_CID) {  // kein Unicode bekannt: Zeichencode
                        // MuPDF setzt das Kennzeichen für den ganzen Lauf hinter einem unbekannten
                        // Zeichen: Leerzeichen und alles ab U+0100 kann kein Zeichencode einer
                        // einfachen Schrift sein und ist gültiges Unicode.
                        // Ein Zeichen mit Code 9 (in CMEX die Klammer "}") meldet MuPDF als Leerzeichen.
                        bool synthetic = ch->flags & (FZ_STEXT_SYNTHETIC | FZ_STEXT_SYNTHETIC_LARGE);
                        char32_t u = synthetic ? 0 : named(ch->font, ch->c);
                        if (!u && !synthetic && ch->c == ' ') u = named(ch->font, 9);
                        if (u) g.c = u;
                        else if (ch->c >= 0x100 || ch->c == ' ') g.c = (char32_t)ch->c;
                        else g.c = tex_extension_char(t->fonts[g.font], ch->c);
                    }
                    lb.join(Rect{g.x0(), g.y0(), g.x1(), g.y1()});
                    t->g.push_back(g);
                }
                tl.last = (uint32_t)t->g.size();
                if (tl.last > tl.first) {
                    tl.box = lb;
                    t->lines.push_back(tl);
                }
            }
        }
    }
    fz_always(c) {
        fz_drop_stext_page(c, st);
        fz_drop_page(c, pg);
    }
    fz_catch(c) {
        caught(c);
        ok = false;
    }
    return ok ? pt : nullptr;
}

}  // namespace boarsview
