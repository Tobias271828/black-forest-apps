#include "mathpreview.h"

#include <algorithm>

namespace boarsview {

namespace {

struct Item {
    enum { Text, Line, Path } kind = Text;
    double x = 0, y = 0;            // Text: Grundlinie; Line: Anfang
    double x2 = 0, y2 = 0;          // Line: Ende
    double size = 0;                // Text: Schriftgröße in px; Line: Strichstärke
    bool italic = false;
    std::string text;
    std::vector<std::pair<double, double>> pts;     // Path (Wurzelzeichen)
};

struct Box {
    double w = 0, asc = 0, desc = 0;
    std::vector<Item> items;
    void add(const Box& b, double dx, double dy) {
        for (Item it : b.items) {
            it.x += dx; it.y += dy; it.x2 += dx; it.y2 += dy;
            for (auto& p : it.pts) { p.first += dx; p.second += dy; }
            items.push_back(std::move(it));
        }
    }
};

struct Ctx {
    PangoLayout* layout;
    Box text(const std::string& s, double size, bool italic) {
        Box b;
        PangoFontDescription* fd = pango_font_description_from_string(
            "STIX Two Math, Latin Modern Math, STIX Two Text, DejaVu Serif, serif");
        pango_font_description_set_absolute_size(fd, size * PANGO_SCALE);
        pango_font_description_set_style(fd, italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
        pango_layout_set_font_description(layout, fd);
        pango_font_description_free(fd);
        pango_layout_set_text(layout, s.c_str(), -1);
        PangoRectangle ink, logical;
        pango_layout_get_pixel_extents(layout, &ink, &logical);
        double base = pango_layout_get_baseline(layout) / (double)PANGO_SCALE;
        b.w = logical.width;
        // Höhe am tatsächlichen Schriftbild ausrichten (Mathe-Schriften haben riesige Zeilenhöhen)
        b.asc = std::clamp(base - ink.y, 0.45 * size, 1.1 * size);
        b.desc = std::clamp(ink.y + ink.height - base, 0.0, 0.5 * size);
        Item it;
        it.kind = Item::Text;
        it.text = s;
        it.size = size;
        it.italic = italic;
        b.items.push_back(std::move(it));
        return b;
    }

    static bool is_variable(const std::u32string& s) {
        if (s.size() != 1) return false;
        char32_t c = s[0];
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0x3b1 && c <= 0x3c9) ||
               c == 0x3d1 || c == 0x3d5 || c == 0x3f5 || c == 0x3f1 || c == 0x3d6;
    }

    Box row(const std::vector<MNode>& kids, double size, const std::string& style) {
        Box out;
        double script_x = -1;       // Beginn der Hoch-/Tiefstellung (beide stehen übereinander)
        double prev_asc = 0.7 * size;
        MNode::Kind prev_kind = MNode::Space;
        for (auto& k : kids) {
            if (k.k == MNode::Sup || k.k == MNode::Sub) {
                Box b = row(k.kids, size * 0.7, style);
                bool again = (prev_kind == MNode::Sup || prev_kind == MNode::Sub) && prev_kind != k.k && script_x >= 0;
                double x = again ? script_x : out.w;
                double dy = k.k == MNode::Sup ? -std::max(0.45 * size, prev_asc - 0.35 * size) : 0.22 * size;
                out.add(b, x + 0.03 * size, dy);
                out.asc = std::max(out.asc, b.asc - dy);
                out.desc = std::max(out.desc, b.desc + dy);
                script_x = x;
                out.w = std::max(out.w, x + b.w + 0.06 * size);
                prev_kind = k.k;
                continue;
            }
            Box b = node(k, size, style);
            out.add(b, out.w, 0);
            out.w += b.w;
            out.asc = std::max(out.asc, b.asc);
            out.desc = std::max(out.desc, b.desc);
            prev_asc = b.asc;
            prev_kind = k.k;
            script_x = -1;
        }
        return out;
    }

    Box node(const MNode& n, double size, const std::string& style) {
        switch (n.k) {
            case MNode::Sym: {
                std::u32string s = n.alts.empty() ? U"" : n.alts[0];
                bool italic = !n.upright && is_variable(s);
                if (!style.empty()) {
                    for (auto& c : s) c = styled_char(style, c);
                    italic = false;
                }
                if (s == U"\u0338") s = U"/";
                Box b = text(to_u8(s), size, italic);
                static const std::u32string wide = U"=+−<>≤≥≠≈≡∼→←↔⇒⇐⇔↦∈∉⊂⊆⊃⊇∪∩×⋅·±∓∧∨⊕⊗≪≫≃≅∝";
                if (s.size() == 1 && wide.find(s[0]) != std::u32string::npos) {     // Luft um Relationen
                    Box sp;
                    sp.add(b, 0.22 * size, 0);
                    sp.w = b.w + 0.44 * size;
                    sp.asc = b.asc;
                    sp.desc = b.desc;
                    return sp;
                }
                return b;
            }
            case MNode::Space: {
                Box b;
                b.w = (n.name == "hard" ? 0.45 : 0.25) * size;
                return b;
            }
            case MNode::Row:
                return row(n.kids, size, style);
            case MNode::Sup:
            case MNode::Sub:
                return row({n}, size, style);
            case MNode::Styled:
                return row(n.kids, size, n.name == "pass" ? style : n.name);
            case MNode::Big: {
                Box b = text(to_u8(n.alts[0]), size * 1.45, false);
                Box out;
                out.add(b, 0, 0.18 * size);
                out.w = b.w + 0.08 * size;
                out.asc = std::max(0.0, b.asc - 0.18 * size);
                out.desc = b.desc + 0.18 * size;
                return out;
            }
            case MNode::Frac: {
                Box a = row({n.kids[0]}, size * 0.82, style), b = row({n.kids[1]}, size * 0.82, style);
                Box out;
                double inner = std::max(a.w, b.w) + 0.3 * size;
                double axis = -0.27 * size, gap = 0.16 * size;
                bool binom = n.name == "binom";
                double x0 = 0;
                Box lp, rp;
                if (binom) {
                    lp = text("(", size * 1.9, false);
                    rp = text(")", size * 1.9, false);
                    out.add(lp, 0, 0.42 * size);
                    x0 = lp.w;
                }
                out.add(a, x0 + (inner - a.w) / 2, axis - gap - a.desc);
                out.add(b, x0 + (inner - b.w) / 2, axis + gap + b.asc);
                if (!binom) {
                    Item ln;
                    ln.kind = Item::Line;
                    ln.x = x0 + 0.05 * size; ln.y = axis; ln.x2 = x0 + inner - 0.05 * size; ln.y2 = axis;
                    ln.size = std::max(1.0, size * 0.055);
                    out.items.push_back(ln);
                } else {
                    out.add(rp, x0 + inner, 0.42 * size);
                }
                out.w = x0 + inner + (binom ? rp.w : 0) + 0.06 * size;
                out.asc = -axis + gap + a.asc + a.desc;
                out.desc = axis + gap + b.asc + b.desc;
                return out;
            }
            case MNode::Sqrt: {
                Box in = row({n.kids[0]}, size, style);
                Box out;
                double top = std::max(in.asc, 0.6 * size) + 0.16 * size;
                double bottom = std::max(in.desc, 0.05 * size);
                double hook = 0.55 * size, x0 = 0;
                if (n.kids.size() > 1) {        // Wurzelexponent
                    Box ix = row({n.kids[1]}, size * 0.55, style);
                    out.add(ix, 0, -top * 0.55);
                    x0 = std::max(0.0, ix.w - 0.25 * size);
                }
                Item p;
                p.kind = Item::Path;
                p.size = std::max(1.0, size * 0.06);
                p.pts = {{x0, -top * 0.42}, {x0 + hook * 0.28, -top * 0.5}, {x0 + hook * 0.55, bottom},
                         {x0 + hook, -top}, {x0 + hook + in.w + 0.14 * size, -top}};
                out.items.push_back(p);
                out.add(in, x0 + hook + 0.06 * size, 0);
                out.w = x0 + hook + in.w + 0.22 * size;
                out.asc = top + 0.06 * size;
                out.desc = bottom + 0.04 * size;
                return out;
            }
        }
        return Box{};
    }
};

}  // namespace

double math_draw(cairo_t* cr, GtkWidget* widget, const MNode& tree, double font_px, int width, int height) {
    PangoLayout* layout = gtk_widget_create_pango_layout(widget, nullptr);
    Ctx c{layout};
    Box b = c.node(tree, font_px, "");
    double natural = b.w;
    double total_h = b.asc + b.desc;
    double scale = 1.0;
    if (b.w > width - 8 && b.w > 0) scale = std::max(0.35, (width - 8) / b.w);
    if (total_h * scale > height - 4 && total_h > 0) scale = std::min(scale, (height - 4) / total_h);
    GdkRGBA fg;
    gtk_widget_get_color(widget, &fg);
    gdk_cairo_set_source_rgba(cr, &fg);
    cairo_save(cr);
    cairo_translate(cr, 4, (height - total_h * scale) / 2 + b.asc * scale);
    cairo_scale(cr, scale, scale);
    for (auto& it : b.items) {
        if (it.kind == Item::Text) {
            PangoFontDescription* fd = pango_font_description_from_string(
                "STIX Two Math, Latin Modern Math, STIX Two Text, DejaVu Serif, serif");
            pango_font_description_set_absolute_size(fd, it.size * PANGO_SCALE);
            pango_font_description_set_style(fd, it.italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
            pango_layout_set_font_description(layout, fd);
            pango_font_description_free(fd);
            pango_layout_set_text(layout, it.text.c_str(), -1);
            double base = pango_layout_get_baseline(layout) / (double)PANGO_SCALE;
            cairo_move_to(cr, it.x, it.y - base);
            pango_cairo_show_layout(cr, layout);
        } else if (it.kind == Item::Line) {
            cairo_set_line_width(cr, it.size);
            cairo_move_to(cr, it.x, it.y);
            cairo_line_to(cr, it.x2, it.y2);
            cairo_stroke(cr);
        } else {
            cairo_set_line_width(cr, it.size);
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
            for (size_t i = 0; i < it.pts.size(); i++) {
                if (i == 0) cairo_move_to(cr, it.pts[i].first, it.pts[i].second);
                else cairo_line_to(cr, it.pts[i].first, it.pts[i].second);
            }
            cairo_stroke(cr);
        }
    }
    cairo_restore(cr);
    g_object_unref(layout);
    return natural;
}

}  // namespace boarsview
