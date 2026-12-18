#pragma once

#include <gtk/gtk.h>

#include <string>

namespace Updater {

void startup();
std::string version();
void check(GtkWindow *window, GtkWidget *menuItem, bool asked);

} // namespace Updater
