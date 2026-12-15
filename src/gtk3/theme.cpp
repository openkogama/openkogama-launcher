#include "theme.h"
#include "settings.h"
#include "core/resources.h"
#include "core/util.h"

#include <gio/gio.h>
#include <gtk/gtk.h>

#include <optional>
#include <unordered_map>

namespace {

std::string g_chosenStyle = "retro";
std::string g_chosenTheme;
std::optional<bool> g_desktopDark;
GtkCssProvider *g_provider = nullptr;
int g_nextListenerId = 1;
std::unordered_map<int, std::function<void()>> g_listeners;

const std::unordered_map<std::string, std::string> RetroColors = {
    {"window", "#1d252c"},
    {"text", "#e8e8e8"},
    {"muted", "#8a959e"},
    {"button", "#323d47"},
    {"border", "#323d47"},
    {"hover", "#3f4b56"},
    {"hover-border", "#3f4b56"},
    {"pressed", "#27313a"},
    {"disabled", "#20282f"},
    {"disabled-text", "#626d76"},
    {"disabled-border", "#20282f"},
    {"field", "#11161a"},
    {"alternate", "#192026"},
    {"separator", "#2e3942"},
    {"scroll", "#3f4b56"},
    {"scroll-hover", "#50606c"},
    {"check-border", "#50606c"},
};

const std::unordered_map<std::string, std::string> DarkColors = {
    {"window", "#222222"},
    {"text", "#ffffff"},
    {"muted", "#9d9d9d"},
    {"button", "#3c3c3c"},
    {"border", "#4a4a4a"},
    {"hover", "#464646"},
    {"hover-border", "#5a5a5a"},
    {"pressed", "#333333"},
    {"disabled", "#2a2a2a"},
    {"disabled-text", "#6e6e6e"},
    {"disabled-border", "#333333"},
    {"field", "#2d2d2d"},
    {"alternate", "#262626"},
    {"separator", "#3c3c3c"},
    {"scroll", "#4a4a4a"},
    {"scroll-hover", "#5a5a5a"},
    {"check-border", "#5a5a5a"},
};

const std::unordered_map<std::string, std::string> LightColors = {
    {"window", "#f7f7f7"},
    {"text", "#1b1b1b"},
    {"muted", "#666666"},
    {"button", "#f3f3f3"},
    {"border", "#d4d4d4"},
    {"hover", "#e9e9e9"},
    {"hover-border", "#bdbdbd"},
    {"pressed", "#e0e0e0"},
    {"disabled", "#f6f6f6"},
    {"disabled-text", "#a3a3a3"},
    {"disabled-border", "#e3e3e3"},
    {"field", "#ffffff"},
    {"alternate", "#f7f7f7"},
    {"separator", "#e3e3e3"},
    {"scroll", "#c6c6c6"},
    {"scroll-hover", "#a6a6a6"},
    {"check-border", "#a6a6a6"},
};

bool desktopPrefersDark() {
    if (Util::containsI(Util::envOr("GTK_THEME"), "dark")) return true;

    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    if (src) {
        GSettingsSchema *schema = g_settings_schema_source_lookup(src, "org.gnome.desktop.interface", TRUE);
        if (schema) {
            if (g_settings_schema_has_key(schema, "color-scheme")) {
                GSettings *gs = g_settings_new("org.gnome.desktop.interface");
                gchar *cs = g_settings_get_string(gs, "color-scheme");
                bool isDark = cs && Util::containsI(cs, "dark");
                bool isLight = cs && Util::containsI(cs, "light");
                g_free(cs);
                g_object_unref(gs);
                g_settings_schema_unref(schema);
                if (isDark) return true;
                if (isLight) return false;
            } else {
                g_settings_schema_unref(schema);
            }
        }
    }

    std::string cfg = Util::envOr("XDG_CONFIG_HOME");
    if (cfg.empty()) cfg = Util::envOr("HOME") + "/.config";
    for (const char *sub : {"gtk-4.0", "gtk-3.0"}) {
        bool ok = false;
        std::string text = Util::readFile(cfg + "/" + sub + "/settings.ini", &ok);
        if (!ok) continue;
        for (const auto &line : Util::split(text, '\n', true)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = Util::trim(line.substr(0, eq));
            std::string val = Util::trim(line.substr(eq + 1));
            if (key == "gtk-application-prefer-dark-theme" && (val == "1" || Util::equalsI(val, "true"))) {
                return true;
            }
            if (key == "gtk-theme-name" && Util::containsI(val, "dark")) {
                return true;
            }
        }
    }
    return false;
}

std::string normalizeStyle(const std::string &s) {
    if (s == "classic" || s == "plain") return s;
    return "retro";
}

std::string buildCss() {
    if (g_chosenStyle == "plain") return {};
    std::string css = Resources::text("/launcher.css");
    if (g_chosenStyle == "retro") {
        css += "\n" + Resources::text("/retro.css");
    }
    const auto &colors = (g_chosenStyle == "retro")
                             ? RetroColors
                             : (Theme::dark() ? DarkColors : LightColors);
    for (const auto &[k, v] : colors) {
        css = Util::replaceAll(css, "@" + k + "@", v);
    }
    return css;
}

void refresh() {
    g_desktopDark.reset();
    bool isDark = Theme::dark();

    if (GtkSettings *settings = gtk_settings_get_default()) {
        g_object_set(settings,
                     "gtk-application-prefer-dark-theme", isDark ? TRUE : FALSE,
                     "gtk-enable-mnemonics", FALSE,
                     nullptr);
    }

    GdkScreen *screen = gdk_screen_get_default();
    if (screen) {
        if (!g_provider) {
            g_provider = gtk_css_provider_new();
            gtk_style_context_add_provider_for_screen(
                screen, GTK_STYLE_PROVIDER(g_provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        }
        std::string css = buildCss();
        gtk_css_provider_load_from_data(g_provider, css.c_str(), static_cast<gssize>(css.size()), nullptr);
    }

    auto copy = g_listeners;
    for (const auto &[_, cb] : copy) {
        if (cb) cb();
    }
}

} // namespace

namespace Theme {

void apply() {
    use(Settings::style(), Settings::theme());
}

void use(const std::string &styleName, const std::string &themeName) {
    g_chosenStyle = normalizeStyle(styleName);
    g_chosenTheme = alwaysDark(g_chosenStyle) ? "dark" : themeName;
    refresh();
}

std::vector<std::string> styles() {
    return {"retro", "classic"};
}

std::string style() {
    return g_chosenStyle;
}

bool alwaysDark(const std::string &styleName) {
    return normalizeStyle(styleName) == "retro";
}

bool dark() {
    if (alwaysDark(g_chosenStyle)) return true;
    if (g_chosenTheme == "dark") return true;
    if (g_chosenTheme == "light") return false;
    if (!g_desktopDark) g_desktopDark = desktopPrefersDark();
    return *g_desktopDark;
}

PixbufPtr icon(std::string_view resourcePath, int width, int height) {
    return ImageUtil::fromResource(resourcePath, width, height, !dark());
}

PixbufPtr tintedIcon(std::string_view iconName, uint32_t rgbHex, int size) {
    std::string path = (!iconName.empty() && iconName[0] == '/')
                           ? std::string(iconName)
                           : ("/icons/" + std::string(iconName) + ".svg");
    PixbufPtr pb = ImageUtil::fromResource(path, size, size, false);
    if (!pb) return nullptr;
    PixbufPtr rgba(gdk_pixbuf_add_alpha(pb.get(), FALSE, 0, 0, 0));
    int w = gdk_pixbuf_get_width(rgba.get());
    int h = gdk_pixbuf_get_height(rgba.get());
    int stride = gdk_pixbuf_get_rowstride(rgba.get());
    guchar *pixels = gdk_pixbuf_get_pixels(rgba.get());
    guchar r = static_cast<guchar>((rgbHex >> 16) & 0xFF);
    guchar g = static_cast<guchar>((rgbHex >> 8) & 0xFF);
    guchar b = static_cast<guchar>(rgbHex & 0xFF);
    for (int y = 0; y < h; ++y) {
        guchar *row = pixels + y * stride;
        for (int x = 0; x < w; ++x) {
            row[x * 4 + 0] = r;
            row[x * 4 + 1] = g;
            row[x * 4 + 2] = b;
        }
    }
    return rgba;
}

void updateTabLabelIcon(GtkWidget *imageWidget, const std::string &iconName, bool mainTab) {
    if (!imageWidget) return;
    if (g_chosenStyle == "retro" && !iconName.empty()) {
        auto pb = tintedIcon(iconName, mainTab ? 0xE8E8E8 : 0xB8C2CA, 16);
        if (pb) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(imageWidget), pb.get());
            gtk_widget_show(imageWidget);
            return;
        }
    }
    gtk_widget_hide(imageWidget);
}

GtkWidget *makeTabLabel(const std::string &text, const std::string &iconName, bool mainTab,
                        GtkWidget **outLabel, GtkWidget **outImage) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *img = gtk_image_new();
    gtk_widget_set_no_show_all(img, TRUE);
    updateTabLabelIcon(img, iconName, mainTab);

    std::string display = (mainTab && g_chosenStyle == "retro") ? Util::toUpper(text) : text;
    GtkWidget *lbl = gtk_label_new(display.c_str());

    gtk_box_pack_start(GTK_BOX(box), img, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_widget_show(lbl);
    gtk_widget_show(box);

    if (outLabel) *outLabel = lbl;
    if (outImage) *outImage = img;
    return box;
}

int addChangedListener(std::function<void()> cb) {
    int id = g_nextListenerId++;
    g_listeners[id] = std::move(cb);
    return id;
}

void removeChangedListener(int id) {
    g_listeners.erase(id);
}

} // namespace Theme
