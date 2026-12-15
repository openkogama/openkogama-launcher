#pragma once

#include "core/imageutil.h"

#include <gtk/gtk.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Theme {

void apply();
void use(const std::string &style, const std::string &theme);
bool dark();

std::vector<std::string> styles();
std::string style();
bool alwaysDark(const std::string &style);

PixbufPtr icon(std::string_view resourcePath, int width = -1, int height = -1);
PixbufPtr tintedIcon(std::string_view iconName, uint32_t rgbHex, int size = 16);

// Build a GtkBox tab label with an optional retro icon (updated on style changes)
GtkWidget *makeTabLabel(const std::string &text, const std::string &iconName, bool mainTab,
                        GtkWidget **outLabel = nullptr, GtkWidget **outImage = nullptr);
void updateTabLabelIcon(GtkWidget *imageWidget, const std::string &iconName, bool mainTab);

int addChangedListener(std::function<void()> cb);
void removeChangedListener(int id);

} // namespace Theme
