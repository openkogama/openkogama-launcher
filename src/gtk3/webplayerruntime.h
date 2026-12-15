#pragma once

#include <gtk/gtk.h>

#include <string>

namespace WebPlayerRuntime {

bool isWebPlayerFile(const std::string &name);
bool ensureInstalled(GtkWindow *parent, const std::string &file);

} // namespace WebPlayerRuntime
