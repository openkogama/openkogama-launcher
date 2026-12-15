#include "admintabs.h"
#include "paths.h"
#include "serverconfigdialog.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"

#include <arpa/inet.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace {

constexpr int ApiTimeoutMs = 3000;
constexpr int PollIntervalMs = 3000;

enum PlayerCols { P_NAME = 0, P_VERSION, P_WORLD, P_JOINED, P_PEER, P_ADMIN, P_NUM };
enum BanCols { B_NAME = 0, B_REASON, B_UNTIL, B_ON, B_KEYS_JSON, B_NUM };
enum AdminCols { A_NAME = 0, A_NUM };

std::string normalizeIpOrName(const std::string &input) {
    std::string s = Util::trim(input);
    if (Util::startsWithI(s, "::ffff:")) {
        struct in_addr v4{};
        std::string tail = s.substr(7);
        if (inet_pton(AF_INET, tail.c_str(), &v4) == 1) return tail;
    }
    return s;
}

void addCol(GtkWidget *tree, const std::string &title, int col, bool expand) {
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(title.c_str(), r, "text", col, nullptr);
    gtk_tree_view_column_set_expand(c, expand ? TRUE : FALSE);
    gtk_tree_view_column_set_resizable(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree), c);
}

std::string formatPlace(const std::string &mode, const std::string &world) {
    if (mode == "avatar") return I18n::tr("AdminTabs", "Avatar editor");
    std::string name = world.empty() ? I18n::tr("AdminTabs", "World") : world;
    if (mode == "build") return I18n::fmt(I18n::tr("AdminTabs", "%1 (build)"), name);
    return name;
}

std::string formatJoined(bool code, bool admin) {
    if (code) return I18n::tr("AdminTabs", "With a code");
    if (admin) return I18n::tr("AdminTabs", "Admin");
    return I18n::tr("AdminTabs", "Directly");
}

} // namespace

AdminTabs::AdminTabs(GtkNotebook *notebook, GtkWidget *statusLabel, GtkWindow *parentWindow)
    : m_parentWindow(parentWindow), m_statusLabel(statusLabel) {

    // Players tab
    {
        GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_margin_top(page, 8);
        m_playersStore = gtk_list_store_new(P_NUM, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                            G_TYPE_STRING, G_TYPE_INT, G_TYPE_BOOLEAN);
        m_playersView = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m_playersStore));
        g_object_unref(m_playersStore);
        addCol(m_playersView, I18n::tr("AdminTabs", "Player"), P_NAME, true);
        addCol(m_playersView, I18n::tr("AdminTabs", "Version"), P_VERSION, false);
        addCol(m_playersView, I18n::tr("AdminTabs", "World"), P_WORLD, false);
        addCol(m_playersView, I18n::tr("AdminTabs", "Joined"), P_JOINED, false);

        GtkWidget *sc = gtk_scrolled_window_new(nullptr, nullptr);
        GtkUtil::addClass(sc, "bordered");
        gtk_container_add(GTK_CONTAINER(sc), m_playersView);
        gtk_box_pack_start(GTK_BOX(page), sc, TRUE, TRUE, 0);

        GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        m_kickBtn = GtkUtil::makeButton(I18n::tr("AdminTabs", "Kick"));
        m_banBtn = GtkUtil::makeButton(I18n::tr("AdminTabs", "Ban..."));
        gtk_box_pack_start(GTK_BOX(actions), m_kickBtn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(actions), m_banBtn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(page), actions, FALSE, FALSE, 0);

        gtk_notebook_append_page(notebook, page, gtk_label_new(I18n::tr("AdminTabs", "Players").c_str()));

        g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_playersView)), "changed",
                         G_CALLBACK(+[](GtkTreeSelection *, gpointer d) { static_cast<AdminTabs *>(d)->updateButtons(); }), this);
        g_signal_connect(m_kickBtn, "clicked",
                         G_CALLBACK(+[](GtkButton *, gpointer d) { static_cast<AdminTabs *>(d)->kickSelected(); }), this);
        g_signal_connect(m_banBtn, "clicked",
                         G_CALLBACK(+[](GtkButton *, gpointer d) { static_cast<AdminTabs *>(d)->banSelected(); }), this);
    }

    // Bans tab
    {
        GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_margin_top(page, 8);
        m_bansStore = gtk_list_store_new(B_NUM, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                         G_TYPE_STRING, G_TYPE_STRING);
        m_bansView = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m_bansStore));
        g_object_unref(m_bansStore);
        addCol(m_bansView, I18n::tr("AdminTabs", "Player"), B_NAME, true);
        addCol(m_bansView, I18n::tr("AdminTabs", "Reason"), B_REASON, false);
        addCol(m_bansView, I18n::tr("AdminTabs", "Until"), B_UNTIL, false);
        addCol(m_bansView, I18n::tr("AdminTabs", "Ban on"), B_ON, false);

        GtkWidget *sc = gtk_scrolled_window_new(nullptr, nullptr);
        GtkUtil::addClass(sc, "bordered");
        gtk_container_add(GTK_CONTAINER(sc), m_bansView);
        gtk_box_pack_start(GTK_BOX(page), sc, TRUE, TRUE, 0);

        GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        m_unbanBtn = GtkUtil::makeButton(I18n::tr("AdminTabs", "Unban"));
        gtk_box_pack_start(GTK_BOX(actions), m_unbanBtn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(page), actions, FALSE, FALSE, 0);

        m_bansPageIndex = gtk_notebook_append_page(notebook, page,
                                                   gtk_label_new(I18n::tr("AdminTabs", "Bans").c_str()));

        g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_bansView)), "changed",
                         G_CALLBACK(+[](GtkTreeSelection *, gpointer d) { static_cast<AdminTabs *>(d)->updateButtons(); }), this);
        g_signal_connect(m_unbanBtn, "clicked",
                         G_CALLBACK(+[](GtkButton *, gpointer d) { static_cast<AdminTabs *>(d)->unbanSelected(); }), this);
    }

    // Admins tab
    {
        GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_margin_top(page, 8);
        GtkWidget *hint = GtkUtil::makeLabel(
            I18n::tr("AdminTabs",
                     "Players with these OpenKogama account names or IP addresses are admins. "
                     "A name only counts for a player signed in with that account. Players on this computer always are."),
            true);
        GtkUtil::addClass(hint, "muted");
        gtk_box_pack_start(GTK_BOX(page), hint, FALSE, FALSE, 0);

        m_adminsStore = gtk_list_store_new(A_NUM, G_TYPE_STRING);
        m_adminsView = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m_adminsStore));
        g_object_unref(m_adminsStore);
        addCol(m_adminsView, I18n::tr("AdminTabs", "Name or IP address"), A_NAME, true);

        GtkWidget *sc = gtk_scrolled_window_new(nullptr, nullptr);
        GtkUtil::addClass(sc, "bordered");
        gtk_container_add(GTK_CONTAINER(sc), m_adminsView);
        gtk_box_pack_start(GTK_BOX(page), sc, TRUE, TRUE, 0);

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        m_addressEntry = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(m_addressEntry),
                                       I18n::tr("AdminTabs", "Account name or IP address").c_str());
        m_addAdminBtn = GtkUtil::makeButton(I18n::tr("AdminTabs", "Add"));
        m_removeAdminBtn = GtkUtil::makeButton(I18n::tr("AdminTabs", "Remove"));
        gtk_box_pack_start(GTK_BOX(row), m_addressEntry, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row), m_addAdminBtn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), m_removeAdminBtn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(page), row, FALSE, FALSE, 0);

        gtk_notebook_append_page(notebook, page, gtk_label_new(I18n::tr("AdminTabs", "Admins").c_str()));

        g_signal_connect(m_addressEntry, "changed",
                         G_CALLBACK(+[](GtkEditable *, gpointer d) { static_cast<AdminTabs *>(d)->updateButtons(); }), this);
        g_signal_connect(m_addressEntry, "activate",
                         G_CALLBACK(+[](GtkEntry *, gpointer d) { static_cast<AdminTabs *>(d)->addAdmin(); }), this);
        g_signal_connect(m_addAdminBtn, "clicked",
                         G_CALLBACK(+[](GtkButton *, gpointer d) { static_cast<AdminTabs *>(d)->addAdmin(); }), this);
        g_signal_connect(m_removeAdminBtn, "clicked",
                         G_CALLBACK(+[](GtkButton *, gpointer d) { static_cast<AdminTabs *>(d)->removeAdmin(); }), this);
        g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_adminsView)), "changed",
                         G_CALLBACK(+[](GtkTreeSelection *, gpointer d) { static_cast<AdminTabs *>(d)->updateButtons(); }), this);
    }

    loadAdmins();
    loadPlayers();
    loadBans();
    updateButtons();

    m_pollTimer = Util::addRepeatingTimerMs(PollIntervalMs, [this]() {
        loadPlayers();
        return true;
    });
}

AdminTabs::~AdminTabs() {
    m_alive.reset();
    Util::cancelTimer(m_pollTimer);
}

void AdminTabs::onTabSwitched(int pageIndex) {
    if (pageIndex == m_bansPageIndex) loadBans();
}

void AdminTabs::setStatus(const std::string &msg) {
    if (!m_statusLabel) return;
    if (msg.empty()) {
        gtk_widget_hide(m_statusLabel);
    } else {
        gtk_label_set_text(GTK_LABEL(m_statusLabel), msg.c_str());
        gtk_widget_show(m_statusLabel);
    }
}

void AdminTabs::updateButtons() {
    bool playerSel = false, playerAdmin = false;
    GtkTreeIter iter;
    GtkTreeModel *model = nullptr;
    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_playersView)), &model, &iter)) {
        playerSel = true;
        gboolean adm = FALSE;
        gtk_tree_model_get(model, &iter, P_ADMIN, &adm, -1);
        playerAdmin = adm != FALSE;
    }
    gtk_widget_set_sensitive(m_kickBtn, playerSel && !playerAdmin);
    gtk_widget_set_sensitive(m_banBtn, playerSel && !playerAdmin);

    bool banSel = gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_bansView)), &model, &iter) != FALSE;
    gtk_widget_set_sensitive(m_unbanBtn, banSel);

    std::string addr = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_addressEntry)));
    gtk_widget_set_sensitive(m_addAdminBtn, !addr.empty());

    bool admSel = gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_adminsView)), &model, &iter) != FALSE;
    gtk_widget_set_sensitive(m_removeAdminBtn, admSel);
}

void AdminTabs::loadPlayers() {
    HttpRequest req;
    req.url = LocalServerUrl + "/api/admin/players";
    req.timeoutMs = ApiTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        int prevPeer = -1;
        GtkTreeIter selIt;
        GtkTreeModel *model = nullptr;
        if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_playersView)), &model, &selIt)) {
            gtk_tree_model_get(model, &selIt, P_PEER, &prevPeer, -1);
        }

        gtk_list_store_clear(m_playersStore);
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!res.ok() || !arr.is_array()) {
            setStatus(I18n::tr("AdminTabs", "The server on this computer is not running."));
            updateButtons();
            return;
        }
        setStatus({});

        for (const auto &p : arr) {
            if (!p.is_object()) continue;
            int peer = JsonUtil::get(p, "peer", 0);
            bool admin = JsonUtil::get(p, "admin", false);
            bool code = JsonUtil::get(p, "code", false);
            std::string name = JsonUtil::get(p, "name", "");
            std::string client = p.contains("client") ? JsonUtil::get(p, "client", "") : JsonUtil::get(p, "version", "");
            std::string mode = JsonUtil::get(p, "mode", "");
            std::string world = JsonUtil::get(p, "world", "");

            GtkTreeIter it;
            gtk_list_store_append(m_playersStore, &it);
            gtk_list_store_set(m_playersStore, &it,
                               P_NAME, name.c_str(),
                               P_VERSION, client.c_str(),
                               P_WORLD, formatPlace(mode, world).c_str(),
                               P_JOINED, formatJoined(code, admin).c_str(),
                               P_PEER, peer,
                               P_ADMIN, admin ? TRUE : FALSE,
                               -1);
            if (peer == prevPeer) {
                gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_playersView)), &it);
            }
        }
        updateButtons();
    });
}

void AdminTabs::loadBans() {
    HttpRequest req;
    req.url = LocalServerUrl + "/api/admin/bans";
    req.timeoutMs = ApiTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        gtk_list_store_clear(m_bansStore);
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!res.ok() || !arr.is_array()) {
            updateButtons();
            return;
        }
        int64_t fiveYearsOut = Util::nowSec() + 5LL * 365LL * 24LL * 3600LL;
        for (const auto &b : arr) {
            if (!b.is_object()) continue;
            std::string name = JsonUtil::get(b, "name", "");
            std::string reason = JsonUtil::get(b, "reason", "");
            std::string untilStr = JsonUtil::get(b, "until", "");
            if (auto ts = Util::parseIsoDateTime(untilStr)) {
                untilStr = (*ts > fiveYearsOut) ? I18n::tr("AdminTabs", "Forever")
                                                : Util::formatLocalDateTime(*ts);
            }
            bool code = JsonUtil::get(b, "code", false);
            std::string banOn = code ? I18n::tr("AdminTabs", "Nickname and IP")
                                     : I18n::tr("AdminTabs", "IP address");
            std::string keysJson = (b.contains("keys") && b["keys"].is_array()) ? b["keys"].dump() : "[]";

            GtkTreeIter it;
            gtk_list_store_append(m_bansStore, &it);
            gtk_list_store_set(m_bansStore, &it,
                               B_NAME, name.c_str(),
                               B_REASON, reason.c_str(),
                               B_UNTIL, untilStr.c_str(),
                               B_ON, banOn.c_str(),
                               B_KEYS_JSON, keysJson.c_str(),
                               -1);
        }
        updateButtons();
    });
}

void AdminTabs::loadAdmins() {
    gtk_list_store_clear(m_adminsStore);
    for (const auto &a : ServerConfigDialog::admins()) {
        GtkTreeIter it;
        gtk_list_store_append(m_adminsStore, &it);
        gtk_list_store_set(m_adminsStore, &it, A_NAME, a.c_str(), -1);
    }
}

void AdminTabs::kickSelected() {
    GtkTreeIter it;
    GtkTreeModel *model = nullptr;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_playersView)), &model, &it)) return;
    int peer = 0;
    gtk_tree_model_get(model, &it, P_PEER, &peer, -1);

    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/admin/kick?peer=" + std::to_string(peer);
    req.contentType = "text/plain";
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        if (!res.ok()) setStatus(I18n::tr("AdminTabs", "Could not kick this player."));
        loadPlayers();
    });
}

void AdminTabs::banSelected() {
    GtkTreeIter it;
    GtkTreeModel *model = nullptr;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_playersView)), &model, &it)) return;
    int peer = 0;
    gchar *nameRaw = nullptr;
    gtk_tree_model_get(model, &it, P_PEER, &peer, P_NAME, &nameRaw, -1);
    std::string playerName = nameRaw ? nameRaw : "";
    g_free(nameRaw);

    GtkWidget *sub = gtk_dialog_new_with_buttons(
        I18n::fmt(I18n::tr("AdminTabs", "Ban %1"), playerName).c_str(),
        m_parentWindow,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("AdminTabs", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("AdminTabs", "Ban").c_str(), GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(sub), 380, -1);
    GtkUtil::addClass(gtk_dialog_get_widget_for_response(GTK_DIALOG(sub), GTK_RESPONSE_ACCEPT), "primary");

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(sub));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_box_pack_start(GTK_BOX(area), grid, TRUE, TRUE, 0);

    GtkWidget *combo = gtk_combo_box_text_new();
    const std::pair<const char *, int> durations[] = {
        {"1 hour", 1}, {"1 day", 24}, {"1 week", 168}, {"30 days", 720}, {"Forever", 87600},
    };
    for (const auto &[lbl, _] : durations) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), I18n::tr("AdminTabs", lbl).c_str());
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 1);

    GtkWidget *reasonEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(reasonEntry), 200);
    gtk_widget_set_hexpand(combo, TRUE);
    gtk_widget_set_hexpand(reasonEntry, TRUE);

    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("AdminTabs", "For:")), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), combo, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("AdminTabs", "Reason:")), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), reasonEntry, 1, 1, 1, 1);

    gtk_widget_show_all(sub);
    gint resp = gtk_dialog_run(GTK_DIALOG(sub));
    int hours = 24;
    std::string reason;
    if (resp == GTK_RESPONSE_ACCEPT) {
        int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
        if (idx >= 0 && idx < 5) hours = durations[idx].second;
        reason = Util::trim(gtk_entry_get_text(GTK_ENTRY(reasonEntry)));
    }
    gtk_widget_destroy(sub);
    if (resp != GTK_RESPONSE_ACCEPT) return;

    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/admin/ban?peer=" + std::to_string(peer) +
              "&hours=" + std::to_string(hours) + "&reason=" + Util::urlEncode(reason);
    req.contentType = "text/plain";
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        if (!res.ok()) setStatus(I18n::tr("AdminTabs", "Could not ban this player."));
        loadPlayers();
        loadBans();
    });
}

void AdminTabs::unbanSelected() {
    GtkTreeIter it;
    GtkTreeModel *model = nullptr;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_bansView)), &model, &it)) return;
    gchar *keysRaw = nullptr;
    gtk_tree_model_get(model, &it, B_KEYS_JSON, &keysRaw, -1);
    auto keys = nlohmann::json::parse(keysRaw ? keysRaw : "[]", nullptr, false);
    g_free(keysRaw);
    if (!keys.is_array() || keys.empty()) return;

    std::string query;
    for (const auto &k : keys) {
        if (!k.is_string()) continue;
        if (!query.empty()) query += "&";
        query += "key=" + Util::urlEncode(k.get<std::string>());
    }
    if (query.empty()) return;

    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/admin/unban?" + query;
    req.contentType = "text/plain";
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        if (!res.ok()) setStatus(I18n::tr("AdminTabs", "Could not lift this ban."));
        loadBans();
    });
}

void AdminTabs::addAdmin() {
    std::string entry = normalizeIpOrName(gtk_entry_get_text(GTK_ENTRY(m_addressEntry)));
    if (entry.empty()) return;
    auto list = ServerConfigDialog::admins();
    for (const auto &existing : list) {
        if (Util::equalsI(existing, entry)) {
            gtk_entry_set_text(GTK_ENTRY(m_addressEntry), "");
            return;
        }
    }
    list.push_back(entry);
    if (!ServerConfigDialog::setAdmins(list)) {
        setStatus(I18n::tr("AdminTabs", "Could not save the admins into server.json. Check it under Advanced."));
        return;
    }
    gtk_entry_set_text(GTK_ENTRY(m_addressEntry), "");
    saveAdmins();
}

void AdminTabs::removeAdmin() {
    GtkTreeIter it;
    GtkTreeModel *model = nullptr;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_adminsView)), &model, &it)) return;
    gchar *val = nullptr;
    gtk_tree_model_get(model, &it, A_NAME, &val, -1);
    std::string target = val ? val : "";
    g_free(val);

    auto list = ServerConfigDialog::admins();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const std::string &a) { return Util::equalsI(a, target); }),
               list.end());
    if (!ServerConfigDialog::setAdmins(list)) {
        setStatus(I18n::tr("AdminTabs", "Could not save the admins into server.json. Check it under Advanced."));
        return;
    }
    saveAdmins();
}

void AdminTabs::saveAdmins() {
    loadAdmins();
    updateButtons();
    nlohmann::json arr = nlohmann::json::array();
    for (const auto &a : ServerConfigDialog::admins()) arr.push_back(a);
    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/admin/admins";
    req.contentType = "application/json";
    req.body = arr.dump();
    req.timeoutMs = ApiTimeoutMs;
    Http::async(std::move(req), nullptr);
}
