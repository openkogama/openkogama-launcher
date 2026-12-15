#include "pluginspage.h"
#include "paths.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/util.h"
#include "core/ziputil.h"

#include <gdk/gdkkeysyms.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <set>
#include <unistd.h>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

constexpr int StatusTimeoutMs = 3000;
constexpr int ReloadTimeoutMs = 30000;

enum Cols { COL_ON = 0, COL_NAME, COL_STATUS, COL_FILE, COL_TIP, COL_NUM };

std::string pluginsDir(bool enabled) {
    return enabled ? (Paths::serverData() + "/plugins")
                   : (Paths::serverData() + "/plugins/disabled");
}

bool isSafeRelative(const std::string &path) {
    if (path.empty() || path[0] == '/' || path.find(':') != std::string::npos) return false;
    auto parts = Util::split(path, '/', true);
    if (parts.empty()) return false;
    for (const auto &p : parts) {
        if (p == "." || p == "..") return false;
    }
    return true;
}

bool addDllBytes(const std::string &fileName, const std::string &bytes) {
    if (fileName.empty() || fileName.find('/') != std::string::npos || fileName.find('\\') != std::string::npos) {
        return false;
    }
    Util::ensureDir(pluginsDir(true));
    unlink((pluginsDir(false) + "/" + fileName).c_str());
    return Util::writeFileAtomic(pluginsDir(true) + "/" + fileName, bytes);
}

bool addZipFile(const std::string &zipPath) {
    ZipArchive zip;
    if (!zip.openFile(zipPath)) return false;
    auto entries = zip.entries();

    // Detect single wrapper folder (unless named "data")
    std::set<std::string> topDirs;
    bool allInDir = true;
    for (const auto &e : entries) {
        if (e.isDir || e.normalizedName.empty()) continue;
        auto slash = e.normalizedName.find('/');
        if (slash == std::string::npos) {
            allInDir = false;
            break;
        }
        topDirs.insert(e.normalizedName.substr(0, slash));
    }
    std::string stripPrefix;
    if (allInDir && topDirs.size() == 1 && !Util::equalsI(*topDirs.begin(), "data")) {
        stripPrefix = *topDirs.begin() + "/";
    }

    int dllCount = 0;
    for (const auto &e : entries) {
        if (e.isDir || e.normalizedName.empty()) continue;
        std::string rel = e.normalizedName;
        if (!stripPrefix.empty() && Util::startsWith(rel, stripPrefix)) {
            rel = rel.substr(stripPrefix.size());
        }
        if (!isSafeRelative(rel)) continue;

        if (Util::startsWithI(rel, "data/")) {
            std::string sub = rel.substr(5);
            if (!isSafeRelative(sub)) continue;
            std::string dst = pluginsDir(true) + "/data/" + sub;
            if (!Util::fileExists(dst)) {
                std::string content;
                if (zip.readEntry(e.index, content)) {
                    Util::writeFileAtomic(dst, content);
                }
            }
        } else if (Util::endsWithI(rel, ".dll")) {
            std::string base = fs::path(rel).filename().string();
            std::string content;
            if (zip.readEntry(e.index, content) && addDllBytes(base, content)) {
                ++dllCount;
            }
        }
    }
    return dllCount > 0;
}

} // namespace

PluginsPage::PluginsPage() {
    m_root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(m_root, 8);

    // Toolbar
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *warn = GtkUtil::makeLabel(
        I18n::tr("PluginsPage", "Only add plugins you trust: they run on this computer like any other program."),
        true);
    GtkUtil::addClass(warn, "muted");
    GtkWidget *reloadBtn = GtkUtil::makeButton(I18n::tr("PluginsPage", "Reload"));
    gtk_widget_set_tooltip_text(reloadBtn,
                                I18n::tr("PluginsPage", "Load the plugins again on the server on this computer").c_str());
    GtkWidget *openBtn = GtkUtil::makeButton(I18n::tr("PluginsPage", "Open folder"));
    GtkWidget *addBtn = GtkUtil::makeButton(I18n::tr("PluginsPage", "Add plugin..."));

    gtk_box_pack_start(GTK_BOX(toolbar), warn, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(toolbar), addBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(toolbar), openBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(toolbar), reloadBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_root), toolbar, FALSE, FALSE, 0);

    m_emptyLabel = GtkUtil::makeLabel(
        I18n::tr("PluginsPage", "No plugins yet. Drop a .dll or .zip file here or click Add plugin."), true);
    GtkUtil::addClass(m_emptyLabel, "muted");
    gtk_widget_set_no_show_all(m_emptyLabel, TRUE);
    gtk_box_pack_start(GTK_BOX(m_root), m_emptyLabel, FALSE, FALSE, 0);

    m_store = gtk_list_store_new(COL_NUM, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING);
    m_treeView = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m_store));
    g_object_unref(m_store);
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(m_treeView), COL_TIP);

    // Column 0: Toggle + Name
    GtkTreeViewColumn *pluginCol = gtk_tree_view_column_new();
    gtk_tree_view_column_set_title(pluginCol, I18n::tr("PluginsPage", "Plugin").c_str());
    gtk_tree_view_column_set_expand(pluginCol, TRUE);
    GtkCellRenderer *toggleR = gtk_cell_renderer_toggle_new();
    GtkCellRenderer *nameR = gtk_cell_renderer_text_new();
    gtk_tree_view_column_pack_start(pluginCol, toggleR, FALSE);
    gtk_tree_view_column_pack_start(pluginCol, nameR, TRUE);
    gtk_tree_view_column_add_attribute(pluginCol, toggleR, "active", COL_ON);
    gtk_tree_view_column_add_attribute(pluginCol, nameR, "text", COL_NAME);
    gtk_tree_view_append_column(GTK_TREE_VIEW(m_treeView), pluginCol);

    // Column 1: Status
    GtkCellRenderer *statusR = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *statusCol = gtk_tree_view_column_new_with_attributes(
        I18n::tr("PluginsPage", "Status").c_str(), statusR, "text", COL_STATUS, nullptr);
    gtk_tree_view_column_set_min_width(statusCol, 160);
    gtk_tree_view_append_column(GTK_TREE_VIEW(m_treeView), statusCol);

    GtkWidget *sc = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(sc, "bordered");
    gtk_container_add(GTK_CONTAINER(sc), m_treeView);
    gtk_box_pack_start(GTK_BOX(m_root), sc, TRUE, TRUE, 0);

    m_statusLabel = GtkUtil::makeLabel(
        I18n::tr("PluginsPage", "The server on this computer is not running, so plugins load the next time it starts."),
        true);
    GtkUtil::addClass(m_statusLabel, "muted");
    gtk_widget_set_no_show_all(m_statusLabel, TRUE);
    gtk_box_pack_start(GTK_BOX(m_root), m_statusLabel, FALSE, FALSE, 0);

    // Drag & drop support for .dll and .zip files
    GtkTargetEntry targets[] = {{const_cast<gchar *>("text/uri-list"), 0, 0}};
    gtk_drag_dest_set(m_root, GTK_DEST_DEFAULT_ALL, targets, 1, GDK_ACTION_COPY);
    g_signal_connect(m_root, "drag-data-received",
                     G_CALLBACK(+[](GtkWidget *, GdkDragContext *, gint, gint,
                                    GtkSelectionData *selData, guint, guint, gpointer data) {
                         gchar **uris = gtk_selection_data_get_uris(selData);
                         if (!uris) return;
                         std::vector<std::string> paths;
                         for (int i = 0; uris[i]; ++i) {
                             gchar *fn = g_filename_from_uri(uris[i], nullptr, nullptr);
                             if (fn) {
                                 std::string p(fn);
                                 g_free(fn);
                                 if (Util::endsWithI(p, ".dll") || Util::endsWithI(p, ".zip")) {
                                     paths.push_back(std::move(p));
                                 }
                             }
                         }
                         g_strfreev(uris);
                         if (!paths.empty()) {
                             auto *self = static_cast<PluginsPage *>(data);
                             std::weak_ptr<bool> weak = self->m_alive;
                             Util::postToMain([self, weak, paths]() {
                                 if (!weak.expired()) self->installFiles(paths);
                             });
                         }
                     }),
                     this);

    g_signal_connect(toggleR, "toggled", G_CALLBACK(+[](GtkCellRendererToggle *, gchar *path, gpointer d) {
        static_cast<PluginsPage *>(d)->toggleRow(path ? path : "");
    }), this);

    g_signal_connect(reloadBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<PluginsPage *>(d)->askServer(true);
    }), this);

    g_signal_connect(openBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) {
        Util::openInFileManager(pluginsDir(true));
    }), nullptr);

    g_signal_connect(addBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<PluginsPage *>(d)->addPluginsDialog();
    }), this);

    g_signal_connect(m_treeView, "key-press-event",
                     G_CALLBACK(+[](GtkWidget *, GdkEventKey *ev, gpointer d) -> gboolean {
                         if (ev->keyval == GDK_KEY_Delete || ev->keyval == GDK_KEY_KP_Delete) {
                             static_cast<PluginsPage *>(d)->removeSelected();
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     this);

    g_signal_connect(m_treeView, "button-press-event",
                     G_CALLBACK(+[](GtkWidget *, GdkEventButton *ev, gpointer d) -> gboolean {
                         if (ev->button == 3) {
                             static_cast<PluginsPage *>(d)->showContextMenu(ev);
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     this);
}

PluginsPage::~PluginsPage() {
    m_alive.reset();
}

GtkWindow *PluginsPage::parentWindow() const {
    GtkWidget *top = m_root ? gtk_widget_get_toplevel(m_root) : nullptr;
    return (top && GTK_IS_WINDOW(top)) ? GTK_WINDOW(top) : nullptr;
}

void PluginsPage::onShown() {
    refresh();
    askServer(false);
}

void PluginsPage::refresh() {
    m_filling = true;
    std::string selectedFile;
    GtkTreeIter selIt;
    GtkTreeModel *model = nullptr;
    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), &model, &selIt)) {
        gchar *f = nullptr;
        gtk_tree_model_get(model, &selIt, COL_FILE, &f, -1);
        if (f) { selectedFile = f; g_free(f); }
    }

    struct Row { std::string base; std::string file; bool on; };
    std::vector<Row> rows;
    auto scan = [&](bool on) {
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator(pluginsDir(on), ec)) {
            if (!entry.is_regular_file()) continue;
            std::string fn = entry.path().filename().string();
            if (!Util::endsWithI(fn, ".dll")) continue;
            rows.push_back({entry.path().stem().string(), fn, on});
        }
    };
    scan(true);
    scan(false);
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        return Util::toLower(a.base) < Util::toLower(b.base);
    });

    gtk_list_store_clear(m_store);
    for (const auto &r : rows) {
        GtkTreeIter it;
        gtk_list_store_append(m_store, &it);
        gtk_list_store_set(m_store, &it,
                           COL_ON, r.on ? TRUE : FALSE,
                           COL_NAME, r.base.c_str(),
                           COL_STATUS, r.on ? I18n::tr("PluginsPage", "On").c_str()
                                            : I18n::tr("PluginsPage", "Off").c_str(),
                           COL_FILE, r.file.c_str(),
                           COL_TIP, "",
                           -1);
        if (r.file == selectedFile) {
            gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), &it);
        }
    }
    gtk_widget_set_visible(m_emptyLabel, rows.empty() ? TRUE : FALSE);
    m_filling = false;
}

void PluginsPage::askServer(bool reload) {
    HttpRequest req;
    req.method = reload ? "POST" : "GET";
    req.url = LocalServerUrl + (reload ? "/api/admin/plugins/reload" : "/api/admin/plugins");
    req.contentType = "text/plain";
    req.timeoutMs = reload ? ReloadTimeoutMs : StatusTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!res.ok() || !arr.is_array()) {
            gtk_widget_show(m_statusLabel);
            return;
        }
        gtk_widget_hide(m_statusLabel);

        struct Info { std::string error; std::vector<std::string> plugins; };
        std::unordered_map<std::string, Info> byFile;
        for (const auto &item : arr) {
            if (!item.is_object()) continue;
            std::string fn = Util::toLower(JsonUtil::get(item, "file", ""));
            if (fn.empty()) continue;
            Info info;
            info.error = JsonUtil::get(item, "error", "");
            if (item.contains("plugins") && item["plugins"].is_array()) {
                for (const auto &p : item["plugins"]) {
                    if (p.is_string()) info.plugins.push_back(p.get<std::string>());
                }
            }
            byFile[fn] = std::move(info);
        }

        GtkTreeIter it;
        if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(m_store), &it)) {
            do {
                gboolean on = FALSE;
                gchar *fileRaw = nullptr;
                gtk_tree_model_get(GTK_TREE_MODEL(m_store), &it, COL_ON, &on, COL_FILE, &fileRaw, -1);
                std::string file = fileRaw ? fileRaw : "";
                g_free(fileRaw);

                std::string status = I18n::tr("PluginsPage", "Off");
                std::string tip;
                if (on) {
                    auto found = byFile.find(Util::toLower(file));
                    if (found == byFile.end()) {
                        status = I18n::tr("PluginsPage", "Not loaded yet");
                        tip = I18n::tr("PluginsPage", "Click Reload to load it");
                    } else if (!found->second.error.empty()) {
                        status = I18n::tr("PluginsPage", "Failed to load");
                        tip = found->second.error;
                    } else if (found->second.plugins.empty()) {
                        status = I18n::tr("PluginsPage", "Library");
                        tip = I18n::tr("PluginsPage", "Has no plugin of its own, other plugins can use it");
                    } else {
                        status = I18n::tr("PluginsPage", "Running");
                        tip = Util::join(found->second.plugins, "\n");
                    }
                }
                gtk_list_store_set(m_store, &it, COL_STATUS, status.c_str(), COL_TIP, tip.c_str(), -1);
            } while (gtk_tree_model_iter_next(GTK_TREE_MODEL(m_store), &it));
        }
    });
}

void PluginsPage::installFiles(const std::vector<std::string> &paths) {
    std::vector<std::string> failed;
    for (const auto &p : paths) {
        bool ok = false;
        if (Util::endsWithI(p, ".zip")) {
            ok = addZipFile(p);
        } else if (Util::endsWithI(p, ".dll")) {
            bool readOk = false;
            std::string bytes = Util::readFile(p, &readOk);
            if (readOk) ok = addDllBytes(fs::path(p).filename().string(), bytes);
        }
        if (!ok) failed.push_back(fs::path(p).filename().string());
    }
    refresh();
    askServer(true);
    if (!failed.empty()) {
        GtkUtil::warningBox(parentWindow(), I18n::tr("PluginsPage", "Add plugin"),
                            I18n::fmt(I18n::tr("PluginsPage", "Could not add: %1"), Util::join(failed, ", ")));
    }
}

void PluginsPage::toggleRow(const std::string &pathStr) {
    if (m_filling) return;
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(m_store), &it, pathStr.c_str())) return;
    gboolean wasOn = FALSE;
    gchar *fileRaw = nullptr;
    gtk_tree_model_get(GTK_TREE_MODEL(m_store), &it, COL_ON, &wasOn, COL_FILE, &fileRaw, -1);
    std::string file = fileRaw ? fileRaw : "";
    g_free(fileRaw);

    bool nextOn = !wasOn;
    std::string src = pluginsDir(wasOn != FALSE) + "/" + file;
    std::string dstDir = pluginsDir(nextOn);
    Util::ensureDir(dstDir);
    std::string dst = dstDir + "/" + file;
    unlink(dst.c_str());

    std::error_code ec;
    fs::rename(src, dst, ec);
    if (ec) {
        GtkUtil::warningBox(parentWindow(), I18n::tr("PluginsPage", "Plugins"),
                            I18n::fmt(I18n::tr("PluginsPage", "Could not move %1."), file));
    }
    std::weak_ptr<bool> weak = m_alive;
    Util::postToMain([this, weak]() {
        if (weak.expired()) return;
        refresh();
        askServer(true);
    });
}

void PluginsPage::removeSelected() {
    GtkTreeIter it;
    GtkTreeModel *model = nullptr;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), &model, &it)) return;
    gboolean on = FALSE;
    gchar *nameRaw = nullptr, *fileRaw = nullptr;
    gtk_tree_model_get(model, &it, COL_ON, &on, COL_NAME, &nameRaw, COL_FILE, &fileRaw, -1);
    std::string name = nameRaw ? nameRaw : "";
    std::string file = fileRaw ? fileRaw : "";
    g_free(nameRaw);
    g_free(fileRaw);

    if (!GtkUtil::questionBox(
            parentWindow(), I18n::tr("PluginsPage", "Remove plugin"),
            I18n::fmt(I18n::tr("PluginsPage", "Remove the plugin \"%1\"? Its saved data is kept."), name),
            I18n::tr("PluginsPage", "Remove"), I18n::tr("PluginsPage", "Cancel"), false)) {
        return;
    }
    unlink((pluginsDir(on != FALSE) + "/" + file).c_str());
    refresh();
    askServer(true);
}

void PluginsPage::addPluginsDialog() {
    auto files = GtkUtil::openFilesDialog(parentWindow(), I18n::tr("PluginsPage", "Add plugin"),
                                          I18n::tr("PluginsPage", "Plugins (*.dll *.zip)"),
                                          {"*.dll", "*.zip", "*.DLL", "*.ZIP"});
    if (!files.empty()) installFiles(files);
}

void PluginsPage::showContextMenu(GdkEventButton *event) {
    GtkTreePath *path = nullptr;
    if (event && gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(m_treeView),
                                               static_cast<gint>(event->x),
                                               static_cast<gint>(event->y),
                                               &path, nullptr, nullptr, nullptr)) {
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), path);
        gtk_tree_path_free(path);
    }

    GtkTreeIter it;
    GtkTreeModel *model = nullptr;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), &model, &it)) return;
    gboolean on = FALSE;
    gtk_tree_model_get(model, &it, COL_ON, &on, -1);

    GtkWidget *menu = gtk_menu_new();
    GtkUtil::addMenuItem(menu, I18n::tr("PluginsPage", "Show in Explorer"),
                         [on]() { Util::openInFileManager(pluginsDir(on != FALSE)); });
    GtkUtil::addMenuItem(menu, I18n::tr("PluginsPage", "Remove..."), [this]() { removeSelected(); });
    GtkUtil::popupMenu(menu, event);
}
