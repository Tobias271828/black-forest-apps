// Boar's View: schneller PDF-Betrachter (GTK 4 / libadwaita, Rendering mit MuPDF).
//
//   boars-view [datei.pdf ...]
#include "window.h"

#include <adwaita.h>

static void on_activate(GtkApplication* app, gpointer) { boarsview::open_window(app, nullptr); }

static void on_open(GtkApplication* app, GFile** files, int n, const char*, gpointer) {
    for (int i = 0; i < n; i++) {
        char* path = g_file_get_path(files[i]);
        boarsview::open_window(app, path);
        g_free(path);
    }
}

int main(int argc, char** argv) {
    AdwApplication* app = adw_application_new("de.tobimath.BoarsView", G_APPLICATION_HANDLES_OPEN);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), nullptr);
    g_signal_connect(app, "open", G_CALLBACK(on_open), nullptr);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}
