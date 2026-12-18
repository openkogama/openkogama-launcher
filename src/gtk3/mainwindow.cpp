#include "mainwindow.h"
#include "account.h"
#include "assetinstaller.h"
#include "creditsdialog.h"
#include "discordpresence.h"
#include "gamelauncher.h"
#include "gameruntime.h"
#include "installprogressdialog.h"
#include "languages.h"
#include "launchdialog.h"
#include "paths.h"
#include "serverdialog.h"
#include "settings.h"
#include "settingsdialog.h"
#include "theme.h"
#include "tunnel.h"
#include "updater.h"
#include "webplayerruntime.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/imageutil.h"
#include "core/resources.h"
#include "core/util.h"

#include <gdk/gdkkeysyms.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

enum InstCols { IC_ICON = 0, IC_TITLE, IC_PATH, IC_NAME, IC_VERSION, IC_UNITY, IC_NUM };
constexpr std::array<const char *, 6> MainTabIcons = {"gamepad", "star", "globe", "user", "cubes", "floppy"};

std::string versionTitle(const std::string &name, const std::string &version) {
    if (version.empty()) return name;
    if (name.empty() || name == version) return "KoGaMa " + version;
    return name + " (KoGaMa " + version + ")";
}

std::string withLangParam(const std::string &baseUrl) {
    std::string lang = Settings::language();
    if (lang.empty()) return baseUrl;
    return baseUrl + "?lang=" + Util::urlEncode(lang);
}

} // namespace

MainWindow::MainWindow() {
    m_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(m_window), "OpenKogama");
    gtk_window_set_default_size(GTK_WINDOW(m_window), 1000, 680);
    gtk_widget_set_size_request(m_window, 760, 520);
    GtkUtil::addClass(m_window, "main-window");
    GtkUtil::setWindowIcon(GTK_WINDOW(m_window), "/logo.png");

    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(m_window), outer);

    buildMenuBar(outer);

    // Download manager
    m_downloads = std::make_unique<DownloadManager>();
    m_downloads->onJobCompleted = [this](const std::string &kind, int id, const std::string &thumbUrl) {
        if (m_worlds && kind == "map" && !thumbUrl.empty()) {
            m_worlds->setArchiveThumbnail(id, thumbUrl);
        }
    };
    m_downloads->onBatchSettled = [this](const std::string &kind, int lastId) {
        if (m_worlds) m_worlds->refreshAfterImport(kind, lastId);
    };

    // ShareBar directly below menu bar / above tabs
    m_share = std::make_unique<ShareBar>();
    m_share->onSettingsRequested = [this]() { editServerSettings(); };
    m_share->onHostedWorldChanged = [this](int world) {
        if (m_worlds) m_worlds->setHostedWorld(world);
    };
    gtk_box_pack_start(GTK_BOX(outer), m_share->widget(), FALSE, FALSE, 0);

    buildTabs(outer);
    buildVersionsWindow();

    m_downloadsPopup = std::make_unique<DownloadsPopup>(m_downloads.get(), m_downloadsBtn);
    m_downloadsPopup->onShowRequested = [this](const std::string &kind, int id) {
        if (!m_worlds) return;
        if (kind == "map") {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), 0);
            m_worlds->showWorlds(id);
        } else if (kind == "avatar") {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), 3);
            m_worlds->showAvatars(id);
        } else {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), 4);
            m_worlds->showInventory(id);
        }
    };

    m_downloadsListenerId = m_downloads->addChangedListener([this]() { updateDownloadsButton(); });
    updateDownloadsButton();

    // Window signals
    g_signal_connect(m_window, "delete-event", G_CALLBACK(+[](GtkWidget *, GdkEvent *, gpointer d) -> gboolean {
        return static_cast<MainWindow *>(d)->handleCloseRequest() ? FALSE : TRUE;
    }), this);

    g_signal_connect(m_window, "destroy", G_CALLBACK(+[](GtkWidget *, gpointer) {
        gtk_main_quit();
    }), nullptr);

    g_signal_connect(m_window, "key-press-event", G_CALLBACK(+[](GtkWidget *, GdkEventKey *ev, gpointer d) -> gboolean {
        if ((ev->state & GDK_CONTROL_MASK) && (ev->keyval == GDK_KEY_Return || ev->keyval == GDK_KEY_KP_Enter)) {
            static_cast<MainWindow *>(d)->onLaunchTriggered();
            return TRUE;
        }
        return FALSE;
    }), this);

    m_themeListenerId = Theme::addChangedListener([this]() {
        refreshTabStyling();
        updateDownloadsButton();
        loadInstances(selectedInstancePath());
    });
    m_langListenerId = Languages::addChangedListener([this]() { retranslate(); });

    retranslate();
    m_versionsJson = Resources::text("/versions.json");
    loadInstances(Settings::lastInstance());
    fetchVersionsCatalog();
    m_event->load();
}

MainWindow::~MainWindow() {
    m_alive.reset();
    if (m_downloads && m_downloadsListenerId) m_downloads->removeChangedListener(m_downloadsListenerId);
    if (m_themeListenerId) Theme::removeChangedListener(m_themeListenerId);
    if (m_langListenerId) Languages::removeChangedListener(m_langListenerId);
    if (m_versionsWindow) gtk_widget_destroy(m_versionsWindow);
    if (m_share) m_share->stop();
    if (m_worlds) m_worlds->stopServer();
    LaunchDialog::stopServer(m_localServer);
}

void MainWindow::buildMenuBar(GtkWidget *root) {
    GtkWidget *topBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkUtil::addClass(topBar, "top-bar");
    GtkWidget *bar = gtk_menu_bar_new();

    // File menu
    m_fileMenuItem = gtk_menu_item_new_with_label("");
    GtkWidget *fileMenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(m_fileMenuItem), fileMenu);

    m_addVersionMenuItem = GtkUtil::addMenuItem(fileMenu, "", [this]() { onInstallTriggered(); });
    m_versionsMenuItem = GtkUtil::addMenuItem(fileMenu, "", [this]() { openVersionsWindow(); });
    m_openWorldsMenuItem = GtkUtil::addMenuItem(fileMenu, "", [this]() { onLaunchTriggered(); });
    GtkUtil::addMenuSeparator(fileMenu);
    m_settingsMenuItem = GtkUtil::addMenuItem(fileMenu, "", [this]() {
        SettingsDialog dlg(window());
        dlg.run();
    });
    m_serverMenuItem = GtkUtil::addMenuItem(fileMenu, "", [this]() { editServerSettings(); });
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), m_fileMenuItem);

    // Help menu
    m_helpMenuItem = gtk_menu_item_new_with_label("");
    GtkWidget *helpMenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(m_helpMenuItem), helpMenu);

    m_discordMenuItem = GtkUtil::addMenuItem(helpMenu, "",
                                             []() { Util::openExternalUrl("https://discord.gg/u6tKuP3k4M"); });
    m_guideMenuItem = GtkUtil::addMenuItem(
        helpMenu, "", []() { Util::openExternalUrl("https://github.com/openkogama/openkogama-server/blob/main/HOSTING.md"); });
    m_updatesMenuItem = GtkUtil::addMenuItem(helpMenu, "", [this]() {
        Updater::check(window(), m_updatesMenuItem, true);
    });
    m_termsMenuItem = GtkUtil::addMenuItem(helpMenu, "",
                                           []() { Util::openExternalUrl(withLangParam("https://openkogama.org/terms/")); });
    m_privacyMenuItem = GtkUtil::addMenuItem(helpMenu, "",
                                             []() { Util::openExternalUrl(withLangParam("https://openkogama.org/privacy/")); });
    m_creditsMenuItem = GtkUtil::addMenuItem(helpMenu, "", [this]() { CreditsDialog::show(window()); });
    GtkUtil::addMenuSeparator(helpMenu);
    m_aboutMenuItem = GtkUtil::addMenuItem(helpMenu, "", nullptr, false);
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), m_helpMenuItem);

    // Header right controls (version combo, +, Downloads icon/badge)
    GtkWidget *headerBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkUtil::addClass(headerBar, "header-bar");
    gtk_widget_set_margin_end(headerBar, 10);
    gtk_widget_set_margin_top(headerBar, 3);
    gtk_widget_set_margin_bottom(headerBar, 3);

    m_versionCombo = gtk_combo_box_text_new();
    gtk_widget_set_size_request(m_versionCombo, 190, -1);

    m_addVersionBtn = gtk_button_new_with_label("+");
    GtkUtil::addClass(m_addVersionBtn, "square-icon");

    m_downloadsBtn = gtk_button_new();
    GtkUtil::addClass(m_downloadsBtn, "square-icon");

    gtk_box_pack_start(GTK_BOX(headerBar), m_versionCombo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(headerBar), m_addVersionBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(headerBar), m_downloadsBtn, FALSE, FALSE, 0);

    g_signal_connect(m_versionCombo, "changed", G_CALLBACK(+[](GtkComboBox *, gpointer d) {
        static_cast<MainWindow *>(d)->onVersionComboChanged();
    }), this);
    g_signal_connect(m_addVersionBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<MainWindow *>(d)->onInstallTriggered();
    }), this);
    g_signal_connect(m_downloadsBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<MainWindow *>(d);
        if (self->m_downloadsPopup) self->m_downloadsPopup->toggle();
    }), this);

    gtk_box_pack_start(GTK_BOX(topBar), bar, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(topBar), headerBar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), topBar, FALSE, FALSE, 0);
}

void MainWindow::buildTabs(GtkWidget *root) {
    m_notebook = gtk_notebook_new();
    gtk_notebook_set_show_border(GTK_NOTEBOOK(m_notebook), FALSE);
    GtkUtil::addClass(m_notebook, "main-tabs");

    auto wrapPadded = [](GtkWidget *child) {
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_margin_start(box, 12);
        gtk_widget_set_margin_end(box, 12);
        gtk_widget_set_margin_bottom(box, 12);
        gtk_box_pack_start(GTK_BOX(box), child, TRUE, TRUE, 0);
        return box;
    };

    // Tab 0: Worlds
    buildPlayTab();
    gtk_notebook_append_page(
        GTK_NOTEBOOK(m_notebook), wrapPadded(m_playStack),
        Theme::makeTabLabel("Worlds", MainTabIcons[0], true, &m_tabLabels[0], &m_tabImages[0]));

    // Tab 1: Event (hidden until an event is available)
    m_event = std::make_unique<EventPage>();
    GtkWidget *eventWrapped = wrapPadded(m_event->widget());
    gtk_widget_set_no_show_all(eventWrapped, TRUE);
    gtk_notebook_append_page(
        GTK_NOTEBOOK(m_notebook), eventWrapped,
        Theme::makeTabLabel("Event", MainTabIcons[1], true, &m_tabLabels[1], &m_tabImages[1]));
    m_event->onAvailableChanged = [eventWrapped](bool avail) {
        if (avail) {
            gtk_widget_set_no_show_all(eventWrapped, FALSE);
            gtk_widget_show_all(eventWrapped);
        } else {
            gtk_widget_hide(eventWrapped);
        }
    };

    // Tab 2: Servers
    m_servers = std::make_unique<ServersPage>();
    m_servers->onJoinRequested = [this](const std::string &addr) { joinServer(addr); };
    gtk_notebook_append_page(
        GTK_NOTEBOOK(m_notebook), wrapPadded(m_servers->widget()),
        Theme::makeTabLabel("Servers", MainTabIcons[2], true, &m_tabLabels[2], &m_tabImages[2]));

    // Tab 3: Avatars (VersionPrompt until opened)
    m_avatarsStack = gtk_stack_new();
    m_avatarsPrompt = std::make_unique<VersionPrompt>(VersionPrompt::Avatars);
    m_avatarsPrompt->onAddRequested = [this]() { onInstallTriggered(); };
    m_avatarsPrompt->onOpenRequested = [this]() { onLaunchTriggered(); };
    m_avatarsHostBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_stack_add_named(GTK_STACK(m_avatarsStack), m_avatarsPrompt->widget(), "prompt");
    gtk_stack_add_named(GTK_STACK(m_avatarsStack), m_avatarsHostBox, "content");
    gtk_stack_set_visible_child_name(GTK_STACK(m_avatarsStack), "prompt");
    gtk_notebook_append_page(
        GTK_NOTEBOOK(m_notebook), wrapPadded(m_avatarsStack),
        Theme::makeTabLabel("Avatars", MainTabIcons[3], true, &m_tabLabels[3], &m_tabImages[3]));

    // Tab 4: Inventory (VersionPrompt until opened)
    m_inventoryStack = gtk_stack_new();
    m_inventoryPrompt = std::make_unique<VersionPrompt>(VersionPrompt::Inventory);
    m_inventoryPrompt->onAddRequested = [this]() { onInstallTriggered(); };
    m_inventoryPrompt->onOpenRequested = [this]() { onLaunchTriggered(); };
    m_inventoryHostBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_stack_add_named(GTK_STACK(m_inventoryStack), m_inventoryPrompt->widget(), "prompt");
    gtk_stack_add_named(GTK_STACK(m_inventoryStack), m_inventoryHostBox, "content");
    gtk_stack_set_visible_child_name(GTK_STACK(m_inventoryStack), "prompt");
    gtk_notebook_append_page(
        GTK_NOTEBOOK(m_notebook), wrapPadded(m_inventoryStack),
        Theme::makeTabLabel("Inventory", MainTabIcons[4], true, &m_tabLabels[4], &m_tabImages[4]));

    // Tab 5: Archive (dedicated Maps/Avatars/Models/Items archive tab)
    m_archive = std::make_unique<ArchivePage>();
    m_archive->onImportRequested = [this](const ImportRequest &req, const std::string &thumb) {
        openImport(req, false, thumb);
    };
    m_archive->onClientForYearRequested = [this](const std::string &pub, const std::string &name) {
        offerMapClient(pub, name, true);
    };
    gtk_notebook_append_page(
        GTK_NOTEBOOK(m_notebook), wrapPadded(m_archive->widget()),
        Theme::makeTabLabel("Archive", MainTabIcons[5], true, &m_tabLabels[5], &m_tabImages[5]));

    g_signal_connect(m_notebook, "switch-page", G_CALLBACK(+[](GtkNotebook *, GtkWidget *, guint page, gpointer d) {
        auto *self = static_cast<MainWindow *>(d);
        if (page == 1 && self->m_event) self->m_event->onShown();
        else if (page == 2 && self->m_servers) self->m_servers->refresh();
        else if (page == 3 && self->m_worlds) self->m_worlds->showAvatars();
        else if (page == 4 && self->m_worlds) self->m_worlds->showInventory();
        else if (page == 5 && self->m_archive) self->m_archive->load();
    }), this);

    gtk_box_pack_start(GTK_BOX(root), m_notebook, TRUE, TRUE, 0);
}

void MainWindow::buildPlayTab() {
    m_playStack = gtk_stack_new();

    GtkWidget *welcome = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_valign(welcome, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(welcome, GTK_ALIGN_CENTER);
    GtkUtil::addClass(welcome, "transparent-bg");

    m_welcomeTitle = GtkUtil::makeLabel("", true, 0.5f);
    GtkUtil::addClass(m_welcomeTitle, "title-label");
    m_welcomeDesc = GtkUtil::makeLabel("", true, 0.5f);
    GtkUtil::addClass(m_welcomeDesc, "muted");
    m_openWorldsBtn = GtkUtil::makeButton("", true, 200);
    m_firstVersionBtn = GtkUtil::makeButton("", true, 200);
    gtk_widget_set_halign(m_openWorldsBtn, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(m_firstVersionBtn, GTK_ALIGN_CENTER);

    gtk_box_pack_start(GTK_BOX(welcome), m_welcomeTitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(welcome), m_welcomeDesc, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(welcome), m_openWorldsBtn, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(welcome), m_firstVersionBtn, FALSE, FALSE, 4);

    g_signal_connect(m_openWorldsBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<MainWindow *>(d)->onLaunchTriggered();
    }), this);
    g_signal_connect(m_firstVersionBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<MainWindow *>(d)->onInstallTriggered();
    }), this);

    m_worldsHostBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    gtk_stack_add_named(GTK_STACK(m_playStack), welcome, "welcome");
    gtk_stack_add_named(GTK_STACK(m_playStack), m_worldsHostBox, "worlds");
    gtk_stack_set_visible_child_name(GTK_STACK(m_playStack), "welcome");
}

void MainWindow::buildVersionsWindow() {
    m_versionsWindow = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(m_versionsWindow), I18n::tr("MainWindow", "Versions").c_str());
    gtk_window_set_transient_for(GTK_WINDOW(m_versionsWindow), window());
    gtk_window_set_default_size(GTK_WINDOW(m_versionsWindow), 720, 480);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_versionsWindow), "/logo.png");

    g_signal_connect(m_versionsWindow, "delete-event",
                     G_CALLBACK(+[](GtkWidget *w, GdkEvent *, gpointer) -> gboolean {
                         gtk_widget_hide(w);
                         return TRUE;
                     }), nullptr);

    GtkWidget *page = gtk_dialog_get_content_area(GTK_DIALOG(m_versionsWindow));
    gtk_container_set_border_width(GTK_CONTAINER(page), 12);
    gtk_box_set_spacing(GTK_BOX(page), 8);

    m_versionSearch = gtk_search_entry_new();
    gtk_box_pack_start(GTK_BOX(page), m_versionSearch, FALSE, FALSE, 0);

    m_versionStatus = GtkUtil::makeLabel(I18n::tr("MainWindow", "No versions match your search."), true);
    GtkUtil::addClass(m_versionStatus, "muted");
    gtk_widget_set_no_show_all(m_versionStatus, TRUE);
    gtk_box_pack_start(GTK_BOX(page), m_versionStatus, FALSE, FALSE, 0);

    m_noVersionsBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_valign(m_noVersionsBox, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(m_noVersionsBox, GTK_ALIGN_CENTER);
    GtkWidget *nvTitle = GtkUtil::makeLabel(I18n::tr("MainWindow", "No versions yet"), true, 0.5f);
    GtkUtil::addClass(nvTitle, "title-label");
    GtkWidget *nvDesc = GtkUtil::makeLabel(
        I18n::tr("MainWindow", "Add a game version to download it and start playing."), true, 0.5f);
    GtkUtil::addClass(nvDesc, "muted");
    m_noVersionsBtn = GtkUtil::makeButton(I18n::tr("MainWindow", "Add version..."), true, 200);
    gtk_widget_set_halign(m_noVersionsBtn, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(m_noVersionsBox), nvTitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_noVersionsBox), nvDesc, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(m_noVersionsBox), m_noVersionsBtn, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(page), m_noVersionsBox, TRUE, TRUE, 0);

    m_instancesStore = gtk_list_store_new(IC_NUM, GDK_TYPE_PIXBUF, G_TYPE_STRING, G_TYPE_STRING,
                                          G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    m_instancesFilter = GTK_TREE_MODEL_FILTER(gtk_tree_model_filter_new(GTK_TREE_MODEL(m_instancesStore), nullptr));
    g_object_unref(m_instancesStore);
    gtk_tree_model_filter_set_visible_func(
        m_instancesFilter,
        [](GtkTreeModel *m, GtkTreeIter *it, gpointer d) -> gboolean {
            auto *self = static_cast<MainWindow *>(d);
            if (self->m_versionFilterText.empty()) return TRUE;
            gchar *n = nullptr, *v = nullptr;
            gtk_tree_model_get(m, it, IC_NAME, &n, IC_VERSION, &v, -1);
            bool match = (n && Util::containsI(n, self->m_versionFilterText)) ||
                         (v && Util::containsI(v, self->m_versionFilterText));
            g_free(n);
            g_free(v);
            return match ? TRUE : FALSE;
        },
        this, nullptr);

    m_instancesView = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m_instancesFilter));
    g_object_unref(m_instancesFilter);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(m_instancesView), FALSE);

    GtkTreeViewColumn *col = gtk_tree_view_column_new();
    GtkCellRenderer *pixR = gtk_cell_renderer_pixbuf_new();
    GtkCellRenderer *txtR = gtk_cell_renderer_text_new();
    g_object_set(pixR, "ypad", 4, nullptr);
    g_object_set(txtR, "ypad", 6, "xpad", 8, nullptr);
    gtk_tree_view_column_pack_start(col, pixR, FALSE);
    gtk_tree_view_column_pack_start(col, txtR, TRUE);
    gtk_tree_view_column_add_attribute(col, pixR, "pixbuf", IC_ICON);
    gtk_tree_view_column_add_attribute(col, txtR, "text", IC_TITLE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(m_instancesView), col);

    m_instancesScrolled = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(m_instancesScrolled, "bordered");
    gtk_container_add(GTK_CONTAINER(m_instancesScrolled), m_instancesView);
    gtk_box_pack_start(GTK_BOX(page), m_instancesScrolled, TRUE, TRUE, 0);

    m_selectedVerGroup = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_pack_start(GTK_BOX(m_selectedVerGroup), GtkUtil::makeSeparator(), FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_instNameLbl = GtkUtil::makeLabel(I18n::tr("MainWindow", "No version selected"));
    m_instUnityLbl = GtkUtil::makeLabel("");
    GtkUtil::addClass(m_instUnityLbl, "muted");
    m_moreVersionBtn = GtkUtil::makeFlatIconButton("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", I18n::tr("MainWindow", "More"));
    m_useVersionBtn = GtkUtil::makeButton(I18n::tr("MainWindow", "Open worlds"), true, 96);

    gtk_box_pack_start(GTK_BOX(actions), m_instNameLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), m_instUnityLbl, TRUE, TRUE, 6);
    gtk_box_pack_end(GTK_BOX(actions), m_useVersionBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_moreVersionBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_selectedVerGroup), actions, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), m_selectedVerGroup, FALSE, FALSE, 0);

    g_signal_connect(m_versionSearch, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer d) {
        static_cast<MainWindow *>(d)->filterInstances();
    }), this);
    g_signal_connect(m_noVersionsBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<MainWindow *>(d)->onInstallTriggered();
    }), this);
    g_signal_connect(m_useVersionBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<MainWindow *>(d);
        std::string p = self->selectedInstancePath();
        if (!p.empty() && self->launchInstance(p)) {
            gtk_widget_hide(self->m_versionsWindow);
            gtk_notebook_set_current_page(GTK_NOTEBOOK(self->m_notebook), 0);
        }
    }), this);
    g_signal_connect(m_moreVersionBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<MainWindow *>(d)->showInstanceContextMenu(nullptr);
    }), this);

    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_instancesView)), "changed",
                     G_CALLBACK(+[](GtkTreeSelection *, gpointer d) {
                         auto *self = static_cast<MainWindow *>(d);
                         self->updateInstanceActions();
                     }), this);

    g_signal_connect(m_instancesView, "row-activated",
                     G_CALLBACK(+[](GtkTreeView *, GtkTreePath *, GtkTreeViewColumn *, gpointer d) {
                         auto *self = static_cast<MainWindow *>(d);
                         std::string path = self->selectedInstancePath();
                         if (!path.empty() && self->launchInstance(path)) {
                             gtk_widget_hide(self->m_versionsWindow);
                             gtk_notebook_set_current_page(GTK_NOTEBOOK(self->m_notebook), 0);
                         }
                     }), this);

    g_signal_connect(m_instancesView, "key-press-event",
                     G_CALLBACK(+[](GtkWidget *, GdkEventKey *ev, gpointer d) -> gboolean {
                         auto *self = static_cast<MainWindow *>(d);
                         if (ev->keyval == GDK_KEY_F2) { self->renameSelectedInstance(); return TRUE; }
                         if (ev->keyval == GDK_KEY_Delete || ev->keyval == GDK_KEY_KP_Delete) {
                             self->deleteSelectedInstance(); return TRUE;
                         }
                         return FALSE;
                     }), this);

    g_signal_connect(m_instancesView, "button-press-event",
                     G_CALLBACK(+[](GtkWidget *, GdkEventButton *ev, gpointer d) -> gboolean {
                         if (ev->button == 3) {
                             auto *self = static_cast<MainWindow *>(d);
                             GtkTreePath *path = nullptr;
                             if (gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(self->m_instancesView),
                                                               static_cast<gint>(ev->x),
                                                               static_cast<gint>(ev->y),
                                                               &path, nullptr, nullptr, nullptr)) {
                                 gtk_tree_selection_select_path(
                                     gtk_tree_view_get_selection(GTK_TREE_VIEW(self->m_instancesView)), path);
                                 gtk_tree_path_free(path);
                             } else {
                                 gtk_tree_selection_unselect_all(
                                     gtk_tree_view_get_selection(GTK_TREE_VIEW(self->m_instancesView)));
                             }
                             self->showInstanceContextMenu(ev);
                             return TRUE;
                         }
                         return FALSE;
                     }), this);
}

void MainWindow::openVersionsWindow() {
    gtk_widget_show_all(m_versionsWindow);
    filterInstances();
    updateInstanceActions();
    gtk_window_present(GTK_WINDOW(m_versionsWindow));
}

void MainWindow::refreshTabStyling() {
    const std::array<std::string, 6> names = {
        I18n::tr("MainWindow", "Worlds"),
        I18n::tr("MainWindow", "Event"),
        I18n::tr("MainWindow", "Servers"),
        I18n::tr("MainWindow", "Avatars"),
        I18n::tr("MainWindow", "Inventory"),
        I18n::tr("MainWindow", "Archive"),
    };
    bool retro = (Theme::style() == "retro");
    for (int i = 0; i < 6; ++i) {
        if (m_tabLabels[i]) {
            std::string display = retro ? Util::toUpper(names[i]) : names[i];
            gtk_label_set_text(GTK_LABEL(m_tabLabels[i]), display.c_str());
        }
        Theme::updateTabLabelIcon(m_tabImages[i], MainTabIcons[i], true);
    }
}

void MainWindow::retranslate() {
    gtk_window_set_title(window(), "OpenKogama");
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_fileMenuItem), I18n::tr("MainWindow", "File").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_helpMenuItem), I18n::tr("MainWindow", "Help").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_addVersionMenuItem), I18n::tr("MainWindow", "Add version...").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_versionsMenuItem), I18n::tr("MainWindow", "Versions...").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_openWorldsMenuItem),
                            (I18n::tr("MainWindow", "Open worlds") + " (Ctrl+Enter)").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_settingsMenuItem), I18n::tr("MainWindow", "Settings...").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_serverMenuItem), I18n::tr("MainWindow", "Server and plugins...").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_discordMenuItem), I18n::tr("MainWindow", "Discord").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_guideMenuItem),
                            I18n::tr("MainWindow", "Host a server that stays online...").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_updatesMenuItem), I18n::tr("MainWindow", "Check for updates...").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_termsMenuItem), I18n::tr("MainWindow", "Terms of Use").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_privacyMenuItem), I18n::tr("MainWindow", "Privacy Policy").c_str());
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_creditsMenuItem), I18n::tr("MainWindow", "Credits").c_str());
    std::string ver = Updater::version();
    std::string aboutLbl = "OpenKogama " + (ver.empty() ? "dev" : ver);
    gtk_menu_item_set_label(GTK_MENU_ITEM(m_aboutMenuItem), aboutLbl.c_str());

    gtk_widget_set_tooltip_text(m_addVersionBtn, I18n::tr("MainWindow", "Add version").c_str());
    gtk_widget_set_tooltip_text(m_downloadsBtn, I18n::tr("MainWindow", "Show ongoing and recent downloads").c_str());
    gtk_button_set_label(GTK_BUTTON(m_openWorldsBtn), I18n::tr("MainWindow", "Open my worlds").c_str());
    gtk_button_set_label(GTK_BUTTON(m_firstVersionBtn), I18n::tr("MainWindow", "Add my first version...").c_str());
    if (m_versionsWindow) {
        gtk_window_set_title(GTK_WINDOW(m_versionsWindow), I18n::tr("MainWindow", "Versions").c_str());
    }

    refreshTabStyling();
    updatePlayPage();
    updateDownloadsButton();
}

void MainWindow::show() {
    gtk_widget_show_all(m_window);
    updatePlayPage();
    filterInstances();
    updateInstanceActions();

    if (!m_skipStartupLaunch && !m_instances.empty()) {
        Util::postToMain([this]() { onLaunchTriggered(); });
    }
}

void MainWindow::checkForUpdates() {
    Updater::check(window(), m_updatesMenuItem, false);
}

void MainWindow::fetchVersionsCatalog(std::function<void(bool)> done) {
    HttpRequest req;
    req.url = "https://cdn.openkogama.org/versions.json";
    req.timeoutMs = 15000;
    req.followRedirects = true;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, done = std::move(done)](HttpResponse res) {
        if (weak.expired()) return;
        bool ok = res.ok() && !InstallDialog::parse(res.body).empty();
        if (ok) m_versionsJson = std::move(res.body);
        if (done) done(ok);
    });
}

void MainWindow::loadInstances(const std::string &selectPath) {
    m_instances.clear();
    std::string dir = Paths::instances();
    std::error_code ec;
    if (Util::dirExists(dir)) {
        for (const auto &entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_directory()) continue;
            std::string metaPath = entry.path().string() + "/instance.json";
            bool ok = false;
            auto meta = nlohmann::json::parse(Util::readFile(metaPath, &ok), nullptr, false);
            if (!ok || !meta.is_object()) continue;
            InstanceEntry inst;
            inst.path = entry.path().string();
            inst.name = JsonUtil::get(meta, "name", entry.path().filename().string());
            inst.version = JsonUtil::get(meta, "version", "");
            inst.unityVersion = JsonUtil::get(meta, "unityVersion", "");
            m_instances.push_back(std::move(inst));
        }
    }

    std::sort(m_instances.begin(), m_instances.end(), [](const InstanceEntry &a, const InstanceEntry &b) {
        auto va = Util::Version::parse(a.version);
        auto vb = Util::Version::parse(b.version);
        if (va != vb) return va < vb;
        return a.name < b.name;
    });

    m_updatingCombo = true;
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(m_versionCombo));
    gtk_list_store_clear(m_instancesStore);

    auto defaultIcon = Theme::icon("/unknown.png", 32, 32);
    int selectIdx = m_instances.empty() ? -1 : 0;

    for (size_t i = 0; i < m_instances.size(); ++i) {
        const auto &inst = m_instances[i];
        std::string title = versionTitle(inst.name, inst.version);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_versionCombo), title.c_str());

        PixbufPtr icon;
        std::string iconFile = inst.path + "/icon.png";
        if (Util::fileExists(iconFile)) {
            bool ok = false;
            std::string raw = Util::readFile(iconFile, &ok);
            if (ok) icon = ImageUtil::decodeAny(raw, 32, 32);
        }
        GdkPixbuf *usePb = icon ? icon.get() : defaultIcon.get();

        GtkTreeIter it;
        gtk_list_store_append(m_instancesStore, &it);
        gtk_list_store_set(m_instancesStore, &it,
                           IC_ICON, usePb,
                           IC_TITLE, title.c_str(),
                           IC_PATH, inst.path.c_str(),
                           IC_NAME, inst.name.c_str(),
                           IC_VERSION, inst.version.c_str(),
                           IC_UNITY, inst.unityVersion.c_str(),
                           -1);

        if (!selectPath.empty() && inst.path == selectPath) {
            selectIdx = static_cast<int>(i);
        }
    }

    if (selectIdx >= 0) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(m_versionCombo), selectIdx);
        Settings::setLastInstance(m_instances[static_cast<size_t>(selectIdx)].path);
    }
    m_updatingCombo = false;

    bool hasAny = !m_instances.empty();
    if (m_servers) m_servers->setCanJoin(hasAny);
    if (m_avatarsPrompt) m_avatarsPrompt->setInstalled(hasAny);
    if (m_inventoryPrompt) m_inventoryPrompt->setInstalled(hasAny);

    updatePlayPage();
    filterInstances();

    if (selectIdx >= 0) {
        GtkTreePath *tp = gtk_tree_path_new_from_indices(selectIdx, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_instancesView)), tp);
        gtk_tree_path_free(tp);
    }
    updateInstanceActions();
}

void MainWindow::filterInstances() {
    m_versionFilterText = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_versionSearch)));
    gtk_tree_model_filter_refilter(m_instancesFilter);

    bool any = !m_instances.empty();
    int vis = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(m_instancesFilter), nullptr);

    gtk_widget_set_visible(m_versionSearch, any ? TRUE : FALSE);
    gtk_widget_set_visible(m_noVersionsBox, any ? FALSE : TRUE);
    gtk_widget_set_visible(m_instancesScrolled, any ? TRUE : FALSE);
    gtk_widget_set_visible(m_selectedVerGroup, any ? TRUE : FALSE);
    gtk_widget_set_visible(m_versionStatus, (any && vis == 0) ? TRUE : FALSE);

    if (any) {
        gtk_entry_set_placeholder_text(
            GTK_ENTRY(m_versionSearch),
            I18n::trn("MainWindow", "Search %n version(s)...", static_cast<int>(m_instances.size())).c_str());
    }
}

void MainWindow::updatePlayPage() {
    bool has = !m_instances.empty();
    gtk_label_set_text(GTK_LABEL(m_welcomeTitle),
                       has ? I18n::tr("MainWindow", "Ready to play?").c_str()
                           : I18n::tr("MainWindow", "Let's get started").c_str());
    gtk_label_set_text(GTK_LABEL(m_welcomeDesc),
                       has ? I18n::tr("MainWindow", "Open your worlds to play, build or create something new.").c_str()
                           : I18n::tr("MainWindow", "Add a game version, then choose a world to play or build.").c_str());
    gtk_widget_set_visible(m_openWorldsBtn, has ? TRUE : FALSE);
    gtk_widget_set_visible(m_firstVersionBtn, has ? FALSE : TRUE);
}

void MainWindow::updateInstanceActions() {
    std::string path = selectedInstancePath();
    const auto *inst = findInstance(path);
    if (!inst) {
        gtk_label_set_text(GTK_LABEL(m_instNameLbl), I18n::tr("MainWindow", "No version selected").c_str());
        gtk_label_set_text(GTK_LABEL(m_instUnityLbl), "");
        gtk_widget_set_sensitive(m_moreVersionBtn, FALSE);
        gtk_widget_set_sensitive(m_useVersionBtn, FALSE);
    } else {
        gtk_label_set_text(GTK_LABEL(m_instNameLbl), inst->name.c_str());
        std::string u = inst->unityVersion.empty() ? "" : ("Unity " + inst->unityVersion);
        gtk_label_set_text(GTK_LABEL(m_instUnityLbl), u.c_str());
        gtk_widget_set_sensitive(m_moreVersionBtn, TRUE);
        gtk_widget_set_sensitive(m_useVersionBtn, TRUE);
    }
}

void MainWindow::updateDownloadsButton() {
    int active = m_downloads ? m_downloads->activeCount() : 0;
    const char *iconRes = Theme::dark() ? "/download.svg" : "/download-light.svg";
    if (auto pb = ImageUtil::fromResource(iconRes, 14, 14)) {
        gtk_button_set_image(GTK_BUTTON(m_downloadsBtn), gtk_image_new_from_pixbuf(pb.get()));
        gtk_button_set_always_show_image(GTK_BUTTON(m_downloadsBtn), TRUE);
    }
    std::string badge = active > 0 ? std::to_string(active) : "";
    gtk_button_set_label(GTK_BUTTON(m_downloadsBtn), badge.c_str());
    GtkUtil::setClass(m_downloadsBtn, "downloads-active", active > 0);
}

std::string MainWindow::selectedInstancePath() const {
    if (m_versionsWindow && gtk_widget_get_visible(m_versionsWindow)) {
        GtkTreeIter it;
        GtkTreeModel *m = nullptr;
        if (m_instancesView &&
            gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_instancesView)), &m, &it)) {
            gchar *p = nullptr;
            gtk_tree_model_get(m, &it, IC_PATH, &p, -1);
            std::string out = p ? p : "";
            g_free(p);
            if (!out.empty()) return out;
        }
    }
    int active = m_versionCombo ? gtk_combo_box_get_active(GTK_COMBO_BOX(m_versionCombo)) : -1;
    if (active >= 0 && static_cast<size_t>(active) < m_instances.size()) {
        return m_instances[static_cast<size_t>(active)].path;
    }
    return {};
}

const MainWindow::InstanceEntry *MainWindow::findInstance(const std::string &path) const {
    for (const auto &i : m_instances) {
        if (i.path == path) return &i;
    }
    return nullptr;
}

bool MainWindow::hasRemoteGames() const {
    for (const auto &rc : m_remoteClients) {
        if (auto p = rc.process.lock()) {
            if (p->isRunning()) return true;
        }
    }
    return false;
}

bool MainWindow::isInstanceInUse(const std::string &path) const {
    if (m_worlds && m_activeInstancePath == path) return true;
    auto hasRunning = [&path](const std::vector<RemoteClient> &list) {
        for (const auto &rc : list) {
            if (rc.instancePath == path) {
                if (auto p = rc.process.lock()) {
                    if (p->isRunning()) return true;
                }
            }
        }
        return false;
    };
    return hasRunning(m_remoteClients) || hasRunning(m_worldClients);
}

void MainWindow::onInstallTriggered() {
    if (m_installing) return;
    if (m_versionsJson.empty()) {
        m_installing = true;
        fetchVersionsCatalog([this](bool ok) {
            m_installing = false;
            if (!ok) {
                GtkUtil::warningBox(window(), I18n::tr("MainWindow", "Add version"),
                                    I18n::tr("MainWindow", "Could not fetch the list of game versions."));
                return;
            }
            onInstallTriggered();
        });
        return;
    }

    m_installing = true;
    gtk_widget_set_sensitive(m_addVersionBtn, FALSE);

    InstallDialog dlg(window(), m_versionsJson);
    std::string lastInstalled;
    if (dlg.run()) {
        auto chosen = dlg.selectedVersions();
        for (const auto &v : chosen) {
            std::string name = (chosen.size() == 1) ? dlg.instanceName() : v.version;
            InstallProgressDialog prog(window(), v, name);
            if (!prog.run()) break;
            if (!prog.installedPath().empty()) lastInstalled = prog.installedPath();
        }
    }

    m_installing = false;
    gtk_widget_set_sensitive(m_addVersionBtn, TRUE);

    if (!lastInstalled.empty()) {
        if (m_versionsWindow) gtk_widget_hide(m_versionsWindow);
        loadInstances(lastInstalled);
        gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), 0);
        onLaunchTriggered();
    }
}

void MainWindow::onLaunchTriggered() {
    std::string path = selectedInstancePath();
    if (path.empty()) return;
    if (launchInstance(path)) {
        int cur = gtk_notebook_get_current_page(GTK_NOTEBOOK(m_notebook));
        if (cur != 3 && cur != 4) {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), 0);
        }
    }
}

void MainWindow::onVersionComboChanged() {
    if (m_updatingCombo) return;
    int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_versionCombo));
    if (idx < 0 || static_cast<size_t>(idx) >= m_instances.size()) return;
    std::string path = m_instances[static_cast<size_t>(idx)].path;

    if (hasRemoteGames() || (m_worlds && m_worlds->hasRunningGames())) {
        GtkUtil::infoBox(window(), I18n::tr("MainWindow", "Game running"),
                         I18n::tr("MainWindow", "Close the game before changing its version."));
        for (size_t i = 0; i < m_instances.size(); ++i) {
            if (m_instances[i].path == m_activeInstancePath) {
                m_updatingCombo = true;
                gtk_combo_box_set_active(GTK_COMBO_BOX(m_versionCombo), static_cast<gint>(i));
                m_updatingCombo = false;
                break;
            }
        }
        return;
    }

    Settings::setLastInstance(path);
    if (m_worlds) {
        if (!launchInstance(path)) {
            for (size_t i = 0; i < m_instances.size(); ++i) {
                if (m_instances[i].path == m_activeInstancePath) {
                    m_updatingCombo = true;
                    gtk_combo_box_set_active(GTK_COMBO_BOX(m_versionCombo), static_cast<gint>(i));
                    m_updatingCombo = false;
                    break;
                }
            }
            return;
        }
    }
    if (const auto *inst = findInstance(path)) {
        m_share->setVersion(inst->version);
    }
}

std::string MainWindow::prepareInstanceExe(const std::string &path) {
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(path, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().string();
        if (WebPlayerRuntime::isWebPlayerFile(name)) {
            if (!WebPlayerRuntime::ensureInstalled(window(), entry.path().string())) return {};
            return name;
        }
    }

    std::string dataStem;
    for (const auto &entry : fs::directory_iterator(path, ec)) {
        if (entry.is_directory()) {
            std::string fn = entry.path().filename().string();
            if (Util::endsWith(fn, "_Data")) {
                dataStem = fn.substr(0, fn.size() - 5);
                break;
            }
        }
    }
    if (!dataStem.empty()) {
        std::string expected = dataStem + ".exe";
        if (Util::fileExists(path + "/" + expected)) return expected;
        for (const auto &entry : fs::directory_iterator(path, ec)) {
            if (entry.is_regular_file() && Util::endsWithI(entry.path().filename().string(), ".exe")) {
                std::string target = path + "/" + expected;
                fs::rename(entry.path(), target, ec);
                if (!ec) return expected;
                return entry.path().filename().string();
            }
        }
    }

    for (const auto &entry : fs::directory_iterator(path, ec)) {
        if (entry.is_regular_file() && Util::endsWithI(entry.path().filename().string(), ".exe")) {
            return entry.path().filename().string();
        }
    }
    return {};
}

bool MainWindow::startLocalServer(const std::string &version) {
    LaunchDialog dlg(window(), version);
    if (!dlg.run()) return false;
    if (auto srv = dlg.server()) m_localServer = srv;
    m_localReady = true;
    if (!version.empty()) m_checkedVersions.insert(version);
    return true;
}

void MainWindow::wireWorldsDialog(const std::string &path, const std::string &exe,
                                  const std::shared_ptr<ChildProcess> &server) {
    m_worlds = std::make_unique<WorldsDialog>(path, exe, server, window());

    GtkUtil::clearContainer(m_worldsHostBox);
    GtkUtil::clearContainer(m_avatarsHostBox);
    GtkUtil::clearContainer(m_inventoryHostBox);

    gtk_box_pack_start(GTK_BOX(m_worldsHostBox), m_worlds->worldsPage(), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(m_avatarsHostBox), m_worlds->avatarsPage(), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(m_inventoryHostBox), m_worlds->inventoryPage(), TRUE, TRUE, 0);

    gtk_widget_show_all(m_worldsHostBox);
    gtk_widget_show_all(m_avatarsHostBox);
    gtk_widget_show_all(m_inventoryHostBox);

    gtk_stack_set_visible_child_name(GTK_STACK(m_playStack), "worlds");
    gtk_stack_set_visible_child_name(GTK_STACK(m_avatarsStack), "content");
    gtk_stack_set_visible_child_name(GTK_STACK(m_inventoryStack), "content");

    m_worlds->onLaunchWorldRequested = [this](int world, const std::string &name,
                                              const std::string &published, const std::string &mode) {
        return launchWorldWithPicker(world, name, published, mode);
    };

    m_worlds->onHostRequested = [this](int world, const std::string &name, std::shared_ptr<ChildProcess>) {
        const auto *inst = findInstance(m_activeInstancePath);
        std::string ver = !m_lastWorldVersion.empty() ? m_lastWorldVersion : (inst ? inst->version : "");
        m_share->share(world, name, ver);
    };

    int cur = gtk_notebook_get_current_page(GTK_NOTEBOOK(m_notebook));
    if (cur == 3) m_worlds->showAvatars();
    else if (cur == 4) m_worlds->showInventory();
}

bool MainWindow::launchInstance(const std::string &path) {
    std::string exe = prepareInstanceExe(path);
    if (exe.empty()) {
        GtkUtil::warningBox(window(), I18n::tr("MainWindow", "Launch"),
                            I18n::tr("MainWindow", "Could not find a playable client in this version folder."));
        return false;
    }
    std::string verKey = AssetInstaller::versionOf(path);
    if (!m_localReady || (!verKey.empty() && !m_checkedVersions.count(verKey))) {
        if (!startLocalServer(verKey)) return false;
    }

    m_activeInstancePath = path;
    Settings::setLastInstance(path);
    if (!m_worlds) {
        wireWorldsDialog(path, exe, m_localServer);
    } else {
        m_worlds->setInstance(path, exe, m_localServer);
    }
    if (const auto *inst = findInstance(path)) {
        m_share->setVersion(inst->version);
    }
    return true;
}

void MainWindow::renameSelectedInstance() {
    std::string path = selectedInstancePath();
    const auto *inst = findInstance(path);
    if (!inst) return;
    auto res = GtkUtil::inputBox(window(), I18n::tr("MainWindow", "Rename version"),
                                 I18n::tr("MainWindow", "Name:"), inst->name);
    if (!res) return;
    std::string newName = Util::trim(*res);
    if (newName.empty() || newName == inst->name) return;

    std::string metaPath = path + "/instance.json";
    bool ok = false;
    auto meta = nlohmann::json::parse(Util::readFile(metaPath, &ok), nullptr, false);
    if (!ok || !meta.is_object()) return;
    meta["name"] = newName;
    if (!Util::writeFileAtomic(metaPath, meta.dump(2) + "\n")) {
        GtkUtil::warningBox(window(), I18n::tr("MainWindow", "Rename"),
                            I18n::tr("MainWindow", "Could not save instance.json."));
        return;
    }
    loadInstances(path);
}

void MainWindow::duplicateSelectedInstance() {
    std::string path = selectedInstancePath();
    const auto *inst = findInstance(path);
    if (!inst) return;
    std::string copyName = inst->name + " (copy)";
    std::string dest = Util::uniqueFilePath(Paths::instances(), copyName, "");

    GtkWidget *dlg = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(dlg), I18n::tr("MainWindow", "Duplicate version").c_str());
    gtk_window_set_transient_for(GTK_WINDOW(dlg), window());
    gtk_window_set_modal(GTK_WINDOW(dlg), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dlg), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 340, 100);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 14);
    gtk_box_set_spacing(GTK_BOX(area), 8);
    gtk_box_pack_start(GTK_BOX(area),
                       GtkUtil::makeLabel(I18n::fmt(I18n::tr("MainWindow", "Duplicating %1..."), inst->name)),
                       FALSE, FALSE, 0);
    GtkWidget *bar = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(area), bar, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    std::atomic<bool> done{false};
    bool ok = false;
    std::thread([path, dest, copyName, &done, &ok]() {
        ok = Util::copyRecursive(path, dest);
        if (ok) {
            bool rok = false;
            auto meta = nlohmann::json::parse(Util::readFile(dest + "/instance.json", &rok), nullptr, false);
            if (rok && meta.is_object()) {
                meta["name"] = copyName;
                Util::writeFileAtomic(dest + "/instance.json", meta.dump(2) + "\n");
            }
        }
        done.store(true, std::memory_order_release);
        g_main_context_wakeup(nullptr);
    }).detach();

    while (!done.load(std::memory_order_acquire)) {
        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(bar));
        GtkUtil::processEvents();
        usleep(40000);
    }
    gtk_widget_destroy(dlg);

    if (ok) loadInstances(dest);
}

void MainWindow::deleteSelectedInstance() {
    std::string path = selectedInstancePath();
    const auto *inst = findInstance(path);
    if (!inst) return;
    if (isInstanceInUse(path)) {
        GtkUtil::infoBox(window(), I18n::tr("MainWindow", "Delete version"),
                         I18n::tr("MainWindow", "Switch to another version or close the game before deleting this one."));
        return;
    }
    if (!GtkUtil::questionBox(
            window(), I18n::tr("MainWindow", "Delete version"),
            I18n::fmt(I18n::tr("MainWindow", "Delete \"%1\" and all its files? This can't be undone."), inst->name),
            I18n::tr("MainWindow", "Delete"), I18n::tr("MainWindow", "Cancel"), false)) {
        return;
    }
    std::string root = Util::cleanPath(Paths::instances()) + "/";
    std::string clean = Util::cleanPath(path);
    if (!Util::startsWith(clean, root)) return;
    Util::removeRecursive(clean);
    loadInstances();
}

void MainWindow::showInstanceContextMenu(GdkEventButton *event) {
    std::string path = selectedInstancePath();
    GtkWidget *menu = gtk_menu_new();
    if (path.empty()) {
        GtkUtil::addMenuItem(menu, I18n::tr("MainWindow", "Add version..."), [this]() { onInstallTriggered(); });
    } else {
        bool inUse = isInstanceInUse(path);
        GtkUtil::addMenuItem(menu, I18n::tr("MainWindow", "Open worlds"), [this]() {
            if (launchInstance(selectedInstancePath())) {
                gtk_widget_hide(m_versionsWindow);
                gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), 0);
            }
        });
        GtkUtil::addMenuSeparator(menu);
        GtkUtil::addMenuItem(menu, I18n::tr("MainWindow", "Rename"), [this]() { renameSelectedInstance(); });
        GtkUtil::addMenuItem(menu, I18n::tr("MainWindow", "Make a copy"), [this]() { duplicateSelectedInstance(); });
        GtkUtil::addMenuItem(menu, I18n::tr("MainWindow", "Show in Explorer"),
                             [path]() { Util::openInFileManager(path); });
        GtkUtil::addMenuSeparator(menu);
        std::string delLbl = inUse ? I18n::tr("MainWindow", "Delete... (switch to another version first)")
                                   : I18n::tr("MainWindow", "Delete...");
        GtkUtil::addMenuItem(menu, delLbl, [this]() { deleteSelectedInstance(); }, !inUse);
    }
    GtkUtil::popupMenu(menu, event);
}

bool MainWindow::ensureNickname() {
    if (!Settings::nickname().empty()) return true;
    auto name = GtkUtil::inputBox(window(), I18n::tr("MainWindow", "Nickname"),
                                  I18n::tr("MainWindow", "Choose a nickname shown to other players:"),
                                  "", "", 20);
    if (!name) return false;
    std::string trimmed = Util::trim(*name);
    if (trimmed.empty()) return false;
    Settings::setNickname(trimmed);
    return true;
}

std::string MainWindow::findCompatibleInstance(const std::vector<std::string> &clients) const {
    GameServer check;
    check.clients = clients;
    std::string cur = selectedInstancePath();
    if (const auto *inst = findInstance(cur); inst && check.accepts(inst->version)) {
        return inst->path;
    }
    for (auto it = m_instances.rbegin(); it != m_instances.rend(); ++it) {
        if (check.accepts(it->version)) return it->path;
    }
    return {};
}

bool MainWindow::offerVersion(const std::vector<std::string> &clients, const std::string &title,
                              std::function<void()> retry) {
    GameServer check;
    check.clients = clients;
    auto catalog = InstallDialog::parse(m_versionsJson);
    std::optional<VersionInfo> match;
    for (const auto &v : catalog) {
        if (!v.version.empty() && !v.urls.empty() && check.accepts(v.version)) {
            match = v;
            break;
        }
    }
    if (!match) {
        GtkUtil::warningBox(window(), title,
                            I18n::fmt(I18n::tr("MainWindow", "This server requires KoGaMa %1."),
                                      Util::join(clients, ", ")));
        return false;
    }
    if (!GtkUtil::questionBox(
            window(), title,
            I18n::fmt(I18n::tr("MainWindow", "This server needs KoGaMa %1. Download it now?"), match->version),
            I18n::tr("MainWindow", "Download"), I18n::tr("MainWindow", "Cancel"), true)) {
        return false;
    }
    InstallProgressDialog prog(window(), *match, match->version);
    if (!prog.run() || prog.installedPath().empty()) return false;
    loadInstances(prog.installedPath());
    if (retry) Util::postToMain(std::move(retry));
    return true;
}

void MainWindow::joinServer(const std::string &address) {
    if (address.empty()) return;
    if (!ensureNickname()) return;
    if (Tunnel::isAddress(address)) {
        joinCode(Tunnel::code(address));
        return;
    }

    auto clients = m_servers ? m_servers->clientsOf(address) : std::vector<std::string>{};
    std::string title = m_servers ? m_servers->titleOf(address) : address;
    std::string instPath = findCompatibleInstance(clients);
    if (instPath.empty()) {
        offerVersion(clients, title, [this, address]() { joinServer(address); });
        return;
    }
    std::string exe = prepareInstanceExe(instPath);
    if (exe.empty()) return;

    auto client = GameLauncher::start(instPath, exe, address, "play", 0, window(), {},
                                      [this, address]() { joinServer(address); });
    if (!client) return;
    m_remoteClients.push_back({instPath, client});
    if (m_servers && m_servers->isPublic(address)) {
        DiscordPresence::join(client, address, title);
        m_servers->reportPlaying(client, address);
    }
}

void MainWindow::joinCode(const std::string &code) {
    if (code.empty()) return;
    std::string addr = Tunnel::address(code);

    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("MainWindow", "Join").c_str(), window(),
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("MainWindow", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 360, 110);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 8);
    GtkWidget *lbl = GtkUtil::makeLabel(
        I18n::fmt(I18n::tr("MainWindow", "Looking for %1..."), Tunnel::display(code)), true);
    GtkWidget *bar = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(area), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), bar, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    auto tunnel = Tunnel::join(code);
    bool done = false;
    bool cancelled = false;
    int localPort = 0;
    int world = 0;
    std::string title;
    std::string err;
    std::vector<std::string> clients;

    g_signal_connect(dlg, "response", G_CALLBACK(+[](GtkDialog *, gint, gpointer d) {
        *static_cast<bool *>(d) = true;
    }), &cancelled);

    tunnel->onSaid = [&](const std::string &word, const std::string &rest) {
        if (word == "found") {
            auto j = nlohmann::json::parse(rest, nullptr, false);
            if (j.is_object()) {
                title = JsonUtil::get(j, "title", "");
                world = JsonUtil::get(j, "world", 0);
                clients = Tunnel::clients(j);
                if (m_servers) m_servers->showFound(addr, j);
                if (!title.empty()) {
                    gtk_label_set_text(GTK_LABEL(lbl),
                                       I18n::fmt(I18n::tr("MainWindow", "Connecting to %1..."), title).c_str());
                }
            }
        } else if (word == "ready") {
            localPort = std::atoi(rest.c_str());
            done = true;
        } else if (word == "error") {
            err = rest;
            done = true;
        }
    };
    tunnel->onEnded = [&]() { done = true; };

    while (!done && !cancelled) {
        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(bar));
        GtkUtil::processEvents();
        usleep(30000);
    }
    gtk_widget_destroy(dlg);

    if (cancelled || localPort <= 0) {
        tunnel->stop();
        if (!cancelled && !err.empty()) {
            GtkUtil::warningBox(window(), I18n::tr("MainWindow", "Join"), err);
        }
        return;
    }

    std::string instPath = findCompatibleInstance(clients);
    if (instPath.empty()) {
        tunnel->stop();
        offerVersion(clients, title.empty() ? Tunnel::display(code) : title,
                     [this, code]() { joinCode(code); });
        return;
    }

    std::string exe = prepareInstanceExe(instPath);
    if (exe.empty()) {
        tunnel->stop();
        return;
    }
    if (!m_localReady) startLocalServer(AssetInstaller::versionOf(instPath));

    std::string base = "http://127.0.0.1:" + std::to_string(localPort);
    if (m_servers) m_servers->probeThrough(addr, base, world);

    auto client = GameLauncher::start(instPath, exe, base, "play", world, window(), code,
                                      [this, code]() { joinCode(code); });
    if (!client) {
        tunnel->stop();
        return;
    }
    m_remoteClients.push_back({instPath, client});

    auto prevFin = client->onFinished;
    client->onFinished = [prevFin, tunnel](int c, bool cr) {
        if (prevFin) prevFin(c, cr);
        tunnel->stop();
    };
    if (m_servers && m_servers->isPublic(addr)) {
        DiscordPresence::join(client, addr, title);
        m_servers->reportPlaying(client, addr);
    }
}

void MainWindow::openLink(const std::string &link) {
    // Raise & focus the launcher window on both X11 and Wayland (using forwarded activation token if present).
    std::string startupToken = Links::takeStartupToken();
    if (!startupToken.empty()) {
        gtk_window_set_startup_id(window(), startupToken.c_str());
    }
    gtk_window_deiconify(window());
    gtk_window_present_with_time(window(), GDK_CURRENT_TIME);

    std::string signInCode = Links::signInCodeOf(link);
    if (!signInCode.empty()) {
        auto reply = Account::finishSignIn(signInCode);
        if (!reply.ok()) {
            GtkUtil::warningBox(window(), I18n::tr("MainWindow", "Sign in"), reply.error());
        } else {
            GameLauncher::resumeJoin();
        }
        return;
    }

    if (auto imp = Links::importOf(link)) {
        openImport(*imp, true, {});
        return;
    }

    std::string srv = Links::serverOf(link);
    if (!srv.empty()) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), 2);
        std::string shown = Tunnel::isAddress(srv) ? Tunnel::display(Tunnel::code(srv)) : srv;
        if (GtkUtil::questionBox(
                window(), I18n::tr("MainWindow", "Join server"),
                I18n::fmt(I18n::tr("MainWindow", "Join %1?"), shown),
                I18n::tr("MainWindow", "Join"), I18n::tr("MainWindow", "Cancel"), true)) {
            joinServer(srv);
        }
    }
}

void MainWindow::openImport(const ImportRequest &request, bool askConfirm, const std::string &thumbnailUrl) {
    if (askConfirm) {
        std::string prompt;
        if (request.kind == "item") {
            prompt = I18n::tr("MainWindow", "Add this item to your inventory?");
        } else {
            std::string label = request.name.empty() ? request.kind : request.name;
            prompt = I18n::fmt(I18n::tr("MainWindow", "Download and add \"%1\" to your local server?"), label);
        }
        if (!GtkUtil::questionBox(window(), I18n::tr("MainWindow", "Import"), prompt,
                                  I18n::tr("MainWindow", "Add"), I18n::tr("MainWindow", "Cancel"), true)) {
            return;
        }
    }

    if (request.kind == "map" && !request.published.empty() && Settings::askMapClientVersion()) {
        if (!offerMapClient(request.published, request.name, false)) return;
    }

    if (!m_localReady) {
        std::string path = selectedInstancePath();
        if (!startLocalServer(path.empty() ? "" : AssetInstaller::versionOf(path))) return;
    }

    const auto *inst = findInstance(selectedInstancePath());
    m_downloads->enqueue(request, thumbnailUrl, inst ? inst->version : "");
}

bool MainWindow::offerMapClient(const std::string &published, const std::string &mapName, bool explicitRequest) {
    auto catalog = InstallDialog::parse(m_versionsJson);
    auto best = InstallDialog::bestForDate(catalog, published);
    if (!best) {
        if (explicitRequest) {
            GtkUtil::infoBox(window(), I18n::tr("MainWindow", "Client version"),
                             I18n::tr("MainWindow", "No matching KoGaMa version was found for this map."));
        }
        return true;
    }

    int targetYear = InstallDialog::yearOf(*best);
    for (const auto &inst : m_instances) {
        if (inst.version == best->version) {
            if (explicitRequest && inst.path != m_activeInstancePath) {
                if (GtkUtil::questionBox(
                        window(), I18n::tr("MainWindow", "Switch version"),
                        I18n::fmt(I18n::tr("MainWindow", "KoGaMa %1 is already installed. Switch to it now?"), inst.version),
                        I18n::tr("MainWindow", "Switch"), I18n::tr("MainWindow", "Cancel"), true)) {
                    launchInstance(inst.path);
                    loadInstances(inst.path);
                }
            }
            return true;
        }
    }

    GtkWidget *dlg = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(dlg), I18n::tr("MainWindow", "Matching KoGaMa version").c_str());
    gtk_window_set_transient_for(GTK_WINDOW(dlg), window());
    gtk_window_set_modal(GTK_WINDOW(dlg), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dlg), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 420, -1);

    gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("MainWindow", "Cancel").c_str(), GTK_RESPONSE_CANCEL);
    if (!explicitRequest) {
        gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("MainWindow", "Map only").c_str(), 1);
    }
    GtkWidget *dlBtn = gtk_dialog_add_button(
        GTK_DIALOG(dlg),
        explicitRequest ? I18n::tr("MainWindow", "Download").c_str()
                        : I18n::tr("MainWindow", "Download map & client").c_str(),
        2);
    GtkUtil::addClass(dlBtn, "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), explicitRequest ? 2 : 1);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 10);

    std::string msg = I18n::fmt(
        I18n::tr("MainWindow", "\"%1\" is from %2. Download KoGaMa %3 for best compatibility?"),
        mapName, std::to_string(targetYear), best->version);
    gtk_box_pack_start(GTK_BOX(area), GtkUtil::makeLabel(msg, true), FALSE, FALSE, 0);

    GtkWidget *dontAsk = nullptr;
    if (!explicitRequest) {
        dontAsk = gtk_check_button_new_with_label(
            I18n::tr("MainWindow", "Don't ask again when adding maps").c_str());
        gtk_box_pack_start(GTK_BOX(area), dontAsk, FALSE, FALSE, 0);
    }

    gtk_widget_show_all(dlg);
    gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
    bool suppress = dontAsk && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(dontAsk)) != FALSE;
    gtk_widget_destroy(dlg);

    if (resp == GTK_RESPONSE_CANCEL || resp == GTK_RESPONSE_DELETE_EVENT) {
        return false;
    }
    if (suppress) Settings::setAskMapClientVersion(false);

    if (resp == 2) {
        InstallProgressDialog prog(window(), *best, best->version);
        if (prog.run() && !prog.installedPath().empty()) {
            loadInstances(prog.installedPath());
        }
    }
    return true;
}

std::shared_ptr<ChildProcess> MainWindow::launchWorldWithPicker(int worldId, const std::string &worldName,
                                                                const std::string &published,
                                                                const std::string &mode) {
    std::string publishedDate = Util::trim(published);
    if (publishedDate.empty()) {
        publishedDate = Settings::worldPublishedDate(worldId);
    }
    if (publishedDate.empty() && !worldName.empty()) {
        publishedDate = Settings::lookupCachedArchiveMapDate(worldName);
        if (!publishedDate.empty()) {
            Settings::setWorldPublishedDate(worldId, publishedDate);
        }
    }

    auto catalog = InstallDialog::parse(m_versionsJson);
    auto best = publishedDate.empty() ? std::nullopt : InstallDialog::bestForDate(catalog, publishedDate);
    int bestYear = best ? InstallDialog::yearOf(*best) : 0;
    int mapYear = 0;
    if (publishedDate.size() >= 4) {
        int parsedYear = std::atoi(publishedDate.substr(0, 4).c_str());
        if (parsedYear >= 2011 && parsedYear <= 2100) mapYear = parsedYear;
    }
    if (mapYear <= 0) mapYear = bestYear;

    std::unordered_map<std::string, int> versionYears;
    for (const auto &v : catalog) {
        if (!v.version.empty() && v.timestamp > 0 && !versionYears.count(v.version)) {
            versionYears[v.version] = InstallDialog::yearOf(v);
        }
    }

    struct PickerRow {
        bool downloadable = false;
        std::string path;
        std::string version;
        std::string title;
        std::string unity;
        std::string status;
        bool recommended = false;
        bool current = false;
        int weight = PANGO_WEIGHT_NORMAL;
    };

    bool hasInstalledRecommended = false;
    std::string installedRecommendedVersion;
    if (best) {
        for (const auto &inst : m_instances) {
            auto yit = versionYears.find(inst.version);
            int yr = (yit != versionYears.end()) ? yit->second : 0;
            bool exact = (inst.version == best->version);
            bool sameYear = (bestYear > 0 && yr == bestYear);
            if (exact || sameYear) {
                hasInstalledRecommended = true;
                if (exact || installedRecommendedVersion.empty()) {
                    installedRecommendedVersion = inst.version;
                }
            }
        }
    }

    std::vector<PickerRow> rows;
    if (best && !hasInstalledRecommended) {
        PickerRow r;
        r.downloadable = true;
        r.version = best->version;
        r.title = "KoGaMa " + best->version;
        r.unity = best->unityVersion;
        r.status = I18n::tr("MainWindow", "Recommended (Download)");
        r.recommended = true;
        r.weight = PANGO_WEIGHT_BOLD;
        rows.push_back(std::move(r));
    }

    std::vector<PickerRow> installedRows;
    for (auto it = m_instances.rbegin(); it != m_instances.rend(); ++it) {
        const auto &inst = *it;
        PickerRow r;
        r.path = inst.path;
        r.version = inst.version;
        r.title = versionTitle(inst.name, inst.version);
        r.unity = inst.unityVersion;
        r.current = (inst.path == m_activeInstancePath);
        if (best) {
            auto yit = versionYears.find(inst.version);
            int yr = (yit != versionYears.end()) ? yit->second : 0;
            r.recommended = (inst.version == best->version) || (bestYear > 0 && yr == bestYear);
        }
        if (r.recommended && r.current) {
            r.status = I18n::tr("MainWindow", "Recommended") + " \xE2\x80\xA2 " + I18n::tr("MainWindow", "Current");
            r.weight = PANGO_WEIGHT_BOLD;
        } else if (r.recommended) {
            r.status = I18n::tr("MainWindow", "Recommended");
            r.weight = PANGO_WEIGHT_BOLD;
        } else if (r.current) {
            r.status = I18n::tr("MainWindow", "Current");
        } else {
            r.status = I18n::tr("MainWindow", "Installed");
        }
        installedRows.push_back(std::move(r));
    }

    std::stable_sort(installedRows.begin(), installedRows.end(), [&best](const PickerRow &a, const PickerRow &b) {
        bool aExact = best && a.version == best->version;
        bool bExact = best && b.version == best->version;
        if (aExact != bExact) return aExact;
        if (a.recommended != b.recommended) return a.recommended;
        if (a.current != b.current) return a.current;
        return false;
    });

    for (auto &r : installedRows) rows.push_back(std::move(r));
    if (rows.empty()) return nullptr;

    enum PickerCols { PC_ICON = 0, PC_TITLE, PC_UNITY, PC_STATUS, PC_WEIGHT, PC_INDEX, PC_NUM };

    bool isEdit = (mode == "edit");
    std::string primaryLaunch = isEdit ? I18n::tr("MainWindow", "Build") : I18n::tr("MainWindow", "Play");
    std::string primaryDownload =
        isEdit ? I18n::tr("MainWindow", "Download & Build") : I18n::tr("MainWindow", "Download & Play");

    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("MainWindow", "Choose version").c_str(), window(),
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("MainWindow", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        primaryLaunch.c_str(), GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 520, 340);
    GtkUtil::setWindowIcon(GTK_WINDOW(dlg), "/launch.png");

    GtkWidget *okBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
    GtkUtil::addClass(okBtn, "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 10);

    std::string displayWorld = worldName.empty() ? ("#" + std::to_string(worldId)) : worldName;
    std::string headerText;
    if (best) {
        std::string recVer = !installedRecommendedVersion.empty() ? installedRecommendedVersion : best->version;
        if (mapYear > 0) {
            headerText = I18n::fmt(
                I18n::tr("MainWindow", "Recommended for \"%1\" (%2): KoGaMa %3"),
                displayWorld, std::to_string(mapYear), recVer);
        } else {
            headerText = I18n::fmt(
                I18n::tr("MainWindow", "Recommended for \"%1\": KoGaMa %2"),
                displayWorld, recVer);
        }
    } else {
        headerText = I18n::fmt(
            I18n::tr("MainWindow", "Choose a KoGaMa version for \"%1\":"),
            displayWorld);
    }
    GtkWidget *hdr = GtkUtil::makeLabel(headerText, true);
    GtkUtil::addClass(hdr, "bold-label");
    gtk_box_pack_start(GTK_BOX(area), hdr, FALSE, FALSE, 0);

    GtkListStore *store = gtk_list_store_new(PC_NUM, GDK_TYPE_PIXBUF, G_TYPE_STRING, G_TYPE_STRING,
                                             G_TYPE_STRING, G_TYPE_INT, G_TYPE_INT);
    auto defaultIcon = Theme::icon("/unknown.png", 20, 20);
    auto downloadIcon = Theme::icon("/install.png", 20, 20);
    if (!downloadIcon) downloadIcon = refPixbuf(defaultIcon.get());

    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &r = rows[i];
        PixbufPtr instIcon;
        if (!r.downloadable && !r.path.empty()) {
            std::string iconFile = r.path + "/icon.png";
            if (Util::fileExists(iconFile)) {
                bool ok = false;
                std::string raw = Util::readFile(iconFile, &ok);
                if (ok) instIcon = ImageUtil::decodeAny(raw, 20, 20);
            }
        }
        GdkPixbuf *pb = r.downloadable ? downloadIcon.get() : (instIcon ? instIcon.get() : defaultIcon.get());
        GtkTreeIter it;
        gtk_list_store_append(store, &it);
        gtk_list_store_set(store, &it,
                           PC_ICON, pb,
                           PC_TITLE, r.title.c_str(),
                           PC_UNITY, r.unity.c_str(),
                           PC_STATUS, r.status.c_str(),
                           PC_WEIGHT, r.weight,
                           PC_INDEX, static_cast<gint>(i),
                           -1);
    }

    GtkWidget *tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tree), TRUE);

    {
        GtkTreeViewColumn *col = gtk_tree_view_column_new();
        gtk_tree_view_column_set_title(col, I18n::tr("MainWindow", "Version").c_str());
        gtk_tree_view_column_set_expand(col, TRUE);
        GtkCellRenderer *pr = gtk_cell_renderer_pixbuf_new();
        GtkCellRenderer *tr = gtk_cell_renderer_text_new();
        g_object_set(pr, "ypad", 4, nullptr);
        g_object_set(tr, "ypad", 5, "xpad", 6, nullptr);
        gtk_tree_view_column_pack_start(col, pr, FALSE);
        gtk_tree_view_column_pack_start(col, tr, TRUE);
        gtk_tree_view_column_add_attribute(col, pr, "pixbuf", PC_ICON);
        gtk_tree_view_column_add_attribute(col, tr, "text", PC_TITLE);
        gtk_tree_view_column_add_attribute(col, tr, "weight", PC_WEIGHT);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tree), col);
    }
    {
        GtkCellRenderer *tr = gtk_cell_renderer_text_new();
        g_object_set(tr, "ypad", 5, "xpad", 6, nullptr);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(
            "Unity", tr, "text", PC_UNITY, nullptr);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tree), col);
    }
    {
        GtkCellRenderer *tr = gtk_cell_renderer_text_new();
        g_object_set(tr, "ypad", 5, "xpad", 6, nullptr);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(
            I18n::tr("MainWindow", "Status").c_str(), tr, "text", PC_STATUS, "weight", PC_WEIGHT, nullptr);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tree), col);
    }

    GtkWidget *scrolled = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(scrolled, "bordered");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scrolled), tree);
    gtk_box_pack_start(GTK_BOX(area), scrolled, TRUE, TRUE, 0);

    struct PickerCtx {
        const std::vector<PickerRow> *rows;
        GtkWidget *okBtn;
        std::string launchText;
        std::string downloadText;
        int selectedIdx;
    } ctx{&rows, okBtn, primaryLaunch, primaryDownload, 0};

    auto updateOk = [](GtkTreeSelection *sel, gpointer d) {
        auto *c = static_cast<PickerCtx *>(d);
        GtkTreeModel *m = nullptr;
        GtkTreeIter it;
        if (gtk_tree_selection_get_selected(sel, &m, &it)) {
            gint idx = -1;
            gtk_tree_model_get(m, &it, PC_INDEX, &idx, -1);
            c->selectedIdx = idx;
            bool valid = (idx >= 0 && static_cast<size_t>(idx) < c->rows->size());
            gtk_widget_set_sensitive(c->okBtn, valid ? TRUE : FALSE);
            if (valid) {
                const auto &r = (*c->rows)[static_cast<size_t>(idx)];
                gtk_button_set_label(GTK_BUTTON(c->okBtn),
                                     r.downloadable ? c->downloadText.c_str() : c->launchText.c_str());
            }
        } else {
            c->selectedIdx = -1;
            gtk_widget_set_sensitive(c->okBtn, FALSE);
        }
    };

    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
    gtk_tree_selection_set_mode(sel, GTK_SELECTION_SINGLE);
    g_signal_connect(sel, "changed", G_CALLBACK(+[](GtkTreeSelection *s, gpointer d) {
        auto *c = static_cast<PickerCtx *>(d);
        GtkTreeModel *m = nullptr;
        GtkTreeIter it;
        if (gtk_tree_selection_get_selected(s, &m, &it)) {
            gint idx = -1;
            gtk_tree_model_get(m, &it, PC_INDEX, &idx, -1);
            c->selectedIdx = idx;
            bool valid = (idx >= 0 && static_cast<size_t>(idx) < c->rows->size());
            gtk_widget_set_sensitive(c->okBtn, valid ? TRUE : FALSE);
            if (valid) {
                const auto &r = (*c->rows)[static_cast<size_t>(idx)];
                gtk_button_set_label(GTK_BUTTON(c->okBtn),
                                     r.downloadable ? c->downloadText.c_str() : c->launchText.c_str());
            }
        } else {
            c->selectedIdx = -1;
            gtk_widget_set_sensitive(c->okBtn, FALSE);
        }
    }), &ctx);

    g_signal_connect(tree, "row-activated",
                     G_CALLBACK(+[](GtkTreeView *, GtkTreePath *, GtkTreeViewColumn *, gpointer d) {
                         gtk_dialog_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
                     }), dlg);

    GtkTreePath *firstPath = gtk_tree_path_new_from_indices(0, -1);
    gtk_tree_selection_select_path(sel, firstPath);
    gtk_tree_path_free(firstPath);
    updateOk(sel, &ctx);

    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(tree);
    gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);

    if (resp != GTK_RESPONSE_ACCEPT || ctx.selectedIdx < 0 ||
        static_cast<size_t>(ctx.selectedIdx) >= rows.size()) {
        return nullptr;
    }

    const PickerRow chosen = rows[static_cast<size_t>(ctx.selectedIdx)];
    std::string chosenPath;
    if (chosen.downloadable) {
        if (!best || m_installing) return nullptr;
        m_installing = true;
        gtk_widget_set_sensitive(m_addVersionBtn, FALSE);
        InstallProgressDialog prog(window(), *best, best->version);
        bool ok = prog.run();
        m_installing = false;
        gtk_widget_set_sensitive(m_addVersionBtn, TRUE);
        if (!ok || prog.installedPath().empty()) return nullptr;
        chosenPath = prog.installedPath();
        bool keepActive = (m_worlds && m_worlds->hasRunningGames()) || hasRemoteGames();
        loadInstances(keepActive ? m_activeInstancePath : chosenPath);
    } else {
        chosenPath = chosen.path;
    }

    std::string exe = prepareInstanceExe(chosenPath);
    if (exe.empty()) {
        GtkUtil::warningBox(window(), I18n::tr("MainWindow", "Launch"),
                            I18n::tr("MainWindow", "Could not find a playable client in this version folder."));
        return nullptr;
    }

    std::string verKey = AssetInstaller::versionOf(chosenPath);
    if (!m_localReady || (!verKey.empty() && !m_checkedVersions.count(verKey))) {
        if (!startLocalServer(verKey)) return nullptr;
    }

    const auto *inst = findInstance(chosenPath);
    std::string chosenVer = inst ? inst->version : chosen.version;
    m_lastWorldVersion = chosenVer;

    bool anyRunning = (m_worlds && m_worlds->hasRunningGames()) || hasRemoteGames();
    if (!anyRunning && chosenPath != m_activeInstancePath) {
        m_activeInstancePath = chosenPath;
        Settings::setLastInstance(chosenPath);
        for (size_t i = 0; i < m_instances.size(); ++i) {
            if (m_instances[i].path == chosenPath) {
                m_updatingCombo = true;
                gtk_combo_box_set_active(GTK_COMBO_BOX(m_versionCombo), static_cast<gint>(i));
                m_updatingCombo = false;
                break;
            }
        }
        if (m_worlds) m_worlds->setInstance(chosenPath, exe, m_localServer, false);
        if (m_share) m_share->setVersion(chosenVer);
    }

    auto client = GameLauncher::start(chosenPath, exe, LocalServerUrl, mode, worldId, window());
    if (!client) return nullptr;

    m_worldClients.erase(std::remove_if(m_worldClients.begin(), m_worldClients.end(),
                                        [](const RemoteClient &rc) { return rc.process.expired(); }),
                         m_worldClients.end());
    m_worldClients.push_back({chosenPath, client});
    return client;
}

void MainWindow::editServerSettings() {
    ServerDialog dlg(window());
    if (!dlg.run()) return;
    if (!m_localReady) return;
    if (m_worlds && m_worlds->hasRunningGames()) {
        if (!GtkUtil::questionBox(
                window(), I18n::tr("MainWindow", "Restart server"),
                I18n::tr("MainWindow", "A game is running. Restart the local server now?"),
                I18n::tr("MainWindow", "Restart"), I18n::tr("MainWindow", "Later"), false)) {
            return;
        }
    }
    waitForServerStopAndRestart();
}

void MainWindow::waitForServerStopAndRestart() {
    HttpRequest shut;
    shut.url = LocalServerUrl + "/shutdown";
    shut.timeoutMs = 1500;
    Http::syncUi(shut);

    for (int i = 0; i < 50; ++i) {
        HttpRequest ping;
        ping.url = LocalServerUrl + "/ping";
        ping.timeoutMs = 200;
        if (!Http::syncUi(ping).ok()) break;
        usleep(200000);
    }

    m_localReady = false;
    std::string path = m_activeInstancePath.empty() ? selectedInstancePath() : m_activeInstancePath;
    std::string verKey = path.empty() ? "" : AssetInstaller::versionOf(path);
    if (startLocalServer(verKey)) {
        if (m_worlds && !path.empty()) {
            std::string exe = prepareInstanceExe(path);
            if (!exe.empty()) m_worlds->setInstance(path, exe, m_localServer);
        }
        m_share->restart();
    }
}

bool MainWindow::handleCloseRequest() {
    if (m_share && m_share->players() > 0) {
        int n = m_share->players();
        std::string msg = (n == 1)
                              ? I18n::tr("MainWindow", "A player is in your world. Closing the launcher will disconnect them. Close anyway?")
                              : I18n::tr("MainWindow", "Players are in your world. Closing the launcher will disconnect them. Close anyway?");
        if (!GtkUtil::questionBox(window(), I18n::tr("MainWindow", "Players connected"), msg,
                                  I18n::tr("MainWindow", "Close"), I18n::tr("MainWindow", "Cancel"), false)) {
            return false;
        }
    }
    return true;
}
