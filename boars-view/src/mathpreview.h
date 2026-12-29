// Formelvorschau: setzt den Formelbaum einer Suchanfrage (aus LaTeX oder Typst) mit Pango/Cairo,
// damit man sieht, wonach gesucht wird. Bewusst klein gehalten: Zeilen, Hoch-/Tiefstellung,
// Brüche, Wurzeln, große Operatoren.
#pragma once
#include "mathquery.h"

#include <gtk/gtk.h>

namespace boarsview {

// Zeichnet den Baum linksbündig, vertikal zentriert in (width x height); zu breite Formeln werden
// verkleinert. Liefert die natürliche Breite in Pixeln.
double math_draw(cairo_t* cr, GtkWidget* widget, const MNode& tree, double font_px, int width, int height);

}  // namespace boarsview
