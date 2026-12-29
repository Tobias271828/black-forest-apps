#pragma once
#include <gtk/gtk.h>

namespace boarsview {
// Öffnet ein neues Fenster; path darf nullptr sein.
void open_window(GtkApplication* app, const char* path);
}  // namespace boarsview
