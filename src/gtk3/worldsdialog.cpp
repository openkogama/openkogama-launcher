#include "worldsdialog.h"
#include "gamelauncher.h"
#include "launchdialog.h"
#include "modelpreview.h"
#include "paths.h"
#include "playerprofile.h"
#include "serverconfigdialog.h"
#include "settings.h"
#include "theme.h"
#include "webplayerruntime.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/imageutil.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

constexpr int ApiTimeoutMs = 8000;
constexpr int PluginsTimeoutMs = 120000;
constexpr int MaxConcurrentModels = 4;

std::string guestMode() {
    auto cfg = ServerConfigDialog::current();
    std::string mode = JsonUtil::get(cfg, "joinMode", "play");
    return Util::equalsI(mode, "build") ? "edit" : "play";
}

std::string formatScaleNum(float sc) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4f", sc);
    std::string s(buf);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

} // namespace

WorldsDialog::WorldsDialog(const std::string &path, const std::string &exe,
                           const std::shared_ptr<ChildProcess> &server, GtkWindow *owner)
    : m_owner(owner) {
    buildWorldsTab();
    buildAvatarsTab();
    buildInventoryTab();
    setInstance(path, exe, server);

    m_revTimer = Util::addRepeatingTimerMs(1000, [this]() {
        if (m_worldsTab && gtk_widget_get_mapped(m_worldsTab)) checkRevision();
        return true;
    });

    m_themeListenerId = Theme::addChangedListener([this]() {
        ++m_avatarGen;
        ++m_invGen;
        m_pendingAvatars.clear();
        m_pendingModels.clear();
        m_worldsGrid->clear();
        m_avatarsGrid->clear();
        m_invGrid->clear();
        loadWorlds(0, true);
        loadAvatars(0, true);
        loadInventory(0, true);
    });
}

WorldsDialog::~WorldsDialog() {
    m_alive.reset();
    Util::cancelTimer(m_revTimer);
    if (m_themeListenerId) Theme::removeChangedListener(m_themeListenerId);
}

void WorldsDialog::stopServer() {
    LaunchDialog::stopServer(m_server);
    m_server.reset();
}

void WorldsDialog::setInstance(const std::string &path, const std::string &exe,
                               const std::shared_ptr<ChildProcess> &server, bool reloadWorlds) {
    m_path = path;
    m_exe = exe;
    if (server) m_server = server;

    bool ok = false;
    auto meta = nlohmann::json::parse(Util::readFile(path + "/instance.json", &ok), nullptr, false);
    m_version = meta.is_object() ? JsonUtil::get(meta, "version", "") : "";
    std::string unity = meta.is_object() ? JsonUtil::get(meta, "unityVersion", "") : "";
    m_hasAvatarEditor = !(WebPlayerRuntime::isWebPlayerFile(exe) && Util::startsWith(unity, "3.4"));
    updateAvatarActions();
    if (reloadWorlds) loadWorlds(0, false);
}

void WorldsDialog::setHostedWorld(int world) {
    m_hostedWorld = world;
    updateWorldActions();
}

bool WorldsDialog::hasRunningGames() const {
    for (const auto &wc : m_clients) {
        if (auto c = wc.lock()) {
            if (c->isRunning()) return true;
        }
    }
    return false;
}

// =========================================================================
// TAB 1: WORLDS
// =========================================================================

void WorldsDialog::buildWorldsTab() {
    m_worldsTab = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(m_worldsTab, 8);
    GtkWidget *local = m_worldsTab;

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_worldSearch = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_worldSearch), I18n::tr("WorldsDialog", "Search worlds...").c_str());
    GtkWidget *newBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "&New world..."));
    GtkWidget *impBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "Import..."));
    gtk_box_pack_start(GTK_BOX(toolbar), m_worldSearch, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), newBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), impBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(local), toolbar, FALSE, FALSE, 0);

    m_worldStatus = GtkUtil::makeLabel("", true);
    GtkUtil::addClass(m_worldStatus, "muted");
    gtk_widget_set_no_show_all(m_worldStatus, TRUE);
    gtk_box_pack_start(GTK_BOX(local), m_worldStatus, FALSE, FALSE, 0);

    m_worldsGrid = std::make_unique<TileGrid>(TileGrid::WideTileW, TileGrid::WideTileH, true);
    gtk_box_pack_start(GTK_BOX(local), m_worldsGrid->widget(), TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(local), GtkUtil::makeSeparator(), FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_selectedWorldLbl = GtkUtil::makeLabel("");
    m_moreWorldBtn = GtkUtil::makeFlatIconButton("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", I18n::tr("WorldsDialog", "More"));
    m_hostBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "Host"), false, 96);
    gtk_widget_set_tooltip_text(m_hostBtn, I18n::tr("WorldsDialog", "Play this world and let others join with a code").c_str());
    m_buildBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "&Build"), false, 96);
    m_playBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "&Play"), true, 96);

    gtk_box_pack_start(GTK_BOX(actions), m_selectedWorldLbl, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_playBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_buildBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_hostBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_moreWorldBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(local), actions, FALSE, FALSE, 0);

    g_signal_connect(m_worldSearch, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer d) {
        static_cast<WorldsDialog *>(d)->filterWorlds();
    }), this);
    g_signal_connect(newBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<WorldsDialog *>(d)->createWorldDialog();
    }), this);
    g_signal_connect(impBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<WorldsDialog *>(d)->importWorldsDialog();
    }), this);
    g_signal_connect(m_playBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<WorldsDialog *>(d);
        auto sel = self->m_worldsGrid->selectedIndices();
        if (sel.size() == 1) self->launch("play", self->m_worldsGrid->item(sel[0]).id);
    }), this);
    g_signal_connect(m_buildBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<WorldsDialog *>(d);
        auto sel = self->m_worldsGrid->selectedIndices();
        if (sel.size() == 1) self->launch("edit", self->m_worldsGrid->item(sel[0]).id);
    }), this);
    g_signal_connect(m_hostBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<WorldsDialog *>(d)->hostSelectedWorld();
    }), this);
    g_signal_connect(m_moreWorldBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<WorldsDialog *>(d);
        self->showWorldMenu(self->m_worldsGrid->currentIndex(), nullptr);
    }), this);

    m_worldsGrid->onSelectionChanged = [this]() { updateWorldActions(); };
    m_worldsGrid->onItemActivated = [this](size_t idx) {
        int id = m_worldsGrid->item(idx).id;
        launch(gtk_widget_get_sensitive(m_playBtn) ? "play" : "edit", id);
    };
    m_worldsGrid->onContextMenu = [this](int idx, GdkEventButton *ev) { showWorldMenu(idx, ev); };
    m_worldsGrid->onItemRenamed = [this](size_t idx, const std::string &name) {
        renameWorld(m_worldsGrid->item(idx).id, name);
    };
    m_worldsGrid->onDeletePressed = [this]() { deleteSelectedWorlds(); };
    m_worldsGrid->onRefreshPressed = [this]() { loadWorlds(0, true); };
}

void WorldsDialog::showWorlds(int select) {
    loadWorlds(select > 0 ? select : 0, select < 0);
}

void WorldsDialog::loadWorlds(int selectId, bool refreshPictures) {
    int prevSelected = selectId;
    if (prevSelected <= 0 && m_worldsGrid->currentIndex() >= 0) {
        prevSelected = m_worldsGrid->item(static_cast<size_t>(m_worldsGrid->currentIndex())).id;
    }

    HttpRequest req;
    req.url = LocalServerUrl + "/api/worlds";
    req.timeoutMs = ApiTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, prevSelected, refreshPictures](HttpResponse res) {
        if (weak.expired()) return;
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!res.ok() || !arr.is_array()) {
            gtk_label_set_text(GTK_LABEL(m_worldStatus), I18n::tr("WorldsDialog", "Could not load worlds.").c_str());
            gtk_widget_show(m_worldStatus);
            return;
        }

        // Preserve existing pixbufs keyed by id
        std::unordered_map<int, PixbufPtr> oldPix;
        if (!refreshPictures) {
            for (size_t i = 0; i < m_worldsGrid->count(); ++i) {
                auto &it = m_worldsGrid->item(i);
                if (!it.rawData.empty() && it.pixbuf) oldPix[it.id] = refPixbuf(it.pixbuf.get());
            }
        }

        m_worldsGrid->clear();
        m_worldPublished.clear();
        auto ph = ImageUtil::placeholder(TileGrid::WideImageW, TileGrid::WideImageH, Theme::dark());

        for (const auto &w : arr) {
            if (!w.is_object()) continue;
            int id = JsonUtil::get(w, "id", 0);
            std::string name = JsonUtil::get(w, "name", "");
            bool plat = JsonUtil::get(w, "platformer", false);
            std::string pubAt = JsonUtil::get(w, "publishedAt", "");
            if (id > 0 && !pubAt.empty()) m_worldPublished[id] = pubAt;

            std::vector<std::string> tipLines = {name};
            auto addDate = [&](const char *key, const char *label) {
                if (w.contains(key) && w[key].is_string()) {
                    if (auto ts = Util::parseIsoDateTime(w[key].get<std::string>())) {
                        tipLines.push_back(std::string(label) + ": " + Util::formatLocalDateTime(*ts));
                    }
                }
            };
            addDate("playedAt", "Last played");
            addDate("savedAt", "Saved");
            addDate("publishedAt", "Published");

            TileItem it;
            it.id = id;
            it.key = std::to_string(id);
            it.title = name;
            it.tooltip = Util::join(tipLines, "\n");
            it.platformer = plat;
            auto oit = oldPix.find(id);
            if (oit != oldPix.end()) {
                it.pixbuf = std::move(oit->second);
                it.rawData = "1";
            } else {
                it.pixbuf = refPixbuf(ph.get());
            }
            m_worldsGrid->addItem(std::move(it));
            if (oit == oldPix.end()) loadWorldThumbnail(id);
        }

        int total = static_cast<int>(m_worldsGrid->count());
        gtk_entry_set_placeholder_text(
            GTK_ENTRY(m_worldSearch),
            I18n::trn("WorldsDialog", "Search %n world(s)...", total).c_str());

        m_worldsGrid->rebuildLayout();
        if (prevSelected > 0) m_worldsGrid->selectById(prevSelected, true);
        else if (total > 0) m_worldsGrid->selectIndex(0);
        filterWorlds();
        updateWorldActions();
    });
}

void WorldsDialog::loadWorldThumbnail(int worldId) {
    HttpRequest req;
    req.url = LocalServerUrl + "/images/0/" + std::to_string(worldId) + ".png?v=" + std::to_string(std::max(0, m_revision));
    req.timeoutMs = ApiTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, worldId](HttpResponse res) {
        if (weak.expired() || !res.ok() || res.body.empty()) return;
        auto dec = ImageUtil::decodeAny(res.body);
        if (!dec) return;
        auto cov = ImageUtil::coverScale(dec.get(), TileGrid::WideImageW, TileGrid::WideImageH);
        if (!cov) return;
        int idx = m_worldsGrid->findById(worldId);
        if (idx >= 0) {
            m_worldsGrid->item(static_cast<size_t>(idx)).rawData = "1";
            m_worldsGrid->setItemPixbuf(static_cast<size_t>(idx), std::move(cov));
        }
    });
}

void WorldsDialog::checkRevision() {
    HttpRequest req;
    req.url = LocalServerUrl + "/api/worlds/revision";
    req.timeoutMs = 500;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired() || !res.ok()) return;
        auto j = nlohmann::json::parse(res.body, nullptr, false);
        if (!j.is_object() || !j.contains("revision")) return;
        int rev = JsonUtil::get(j, "revision", -1);
        if (rev < 0) return;
        if (m_revision >= 0 && rev != m_revision) {
            m_revision = rev;
            loadWorlds(0, true);
        } else {
            m_revision = rev;
        }
    });
}

void WorldsDialog::filterWorlds() {
    std::string q = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_worldSearch)));
    for (size_t i = 0; i < m_worldsGrid->count(); ++i) {
        bool match = q.empty() || Util::containsI(m_worldsGrid->item(i).title, q);
        m_worldsGrid->setItemVisible(i, match);
    }
    m_worldsGrid->rebuildLayout();
    if (m_worldsGrid->count() == 0) {
        gtk_label_set_text(GTK_LABEL(m_worldStatus), I18n::tr("WorldsDialog", "No worlds yet.").c_str());
        gtk_widget_show(m_worldStatus);
    } else if (m_worldsGrid->visibleCount() == 0) {
        gtk_label_set_text(GTK_LABEL(m_worldStatus), I18n::tr("WorldsDialog", "No worlds match your search.").c_str());
        gtk_widget_show(m_worldStatus);
    } else {
        gtk_widget_hide(m_worldStatus);
    }
    updateWorldActions();
}

void WorldsDialog::updateWorldActions() {
    auto sel = m_worldsGrid->selectedIndices();
    if (sel.empty()) {
        gtk_label_set_text(GTK_LABEL(m_selectedWorldLbl), "");
        gtk_widget_set_sensitive(m_moreWorldBtn, FALSE);
        gtk_widget_set_sensitive(m_hostBtn, FALSE);
        gtk_widget_set_sensitive(m_buildBtn, FALSE);
        gtk_widget_set_sensitive(m_playBtn, FALSE);
        return;
    }

    gtk_widget_set_sensitive(m_moreWorldBtn, TRUE);
    if (sel.size() == 1) {
        const auto &it = m_worldsGrid->item(sel[0]);
        gtk_label_set_text(GTK_LABEL(m_selectedWorldLbl), it.title.c_str());
        gtk_widget_set_sensitive(m_hostBtn, TRUE);

        bool playOk = true, buildOk = true;
        std::string playTip, buildTip;
        if (m_hostedWorld == it.id) {
            if (guestMode() == "edit") {
                playOk = false;
                playTip = I18n::tr("WorldsDialog", "Your guests join in build (Server settings)");
            } else {
                buildOk = false;
                buildTip = I18n::tr("WorldsDialog", "Your guests join in play (Server settings)");
            }
        }
        gtk_widget_set_sensitive(m_playBtn, playOk ? TRUE : FALSE);
        gtk_widget_set_tooltip_text(m_playBtn, playTip.empty() ? nullptr : playTip.c_str());
        gtk_widget_set_sensitive(m_buildBtn, buildOk ? TRUE : FALSE);
        gtk_widget_set_tooltip_text(m_buildBtn, buildTip.empty() ? nullptr : buildTip.c_str());
    } else {
        gtk_label_set_text(GTK_LABEL(m_selectedWorldLbl),
                           I18n::trn("WorldsDialog", "%n worlds selected", static_cast<int>(sel.size())).c_str());
        gtk_widget_set_sensitive(m_hostBtn, FALSE);
        gtk_widget_set_sensitive(m_buildBtn, FALSE);
        gtk_widget_set_sensitive(m_playBtn, FALSE);
    }
}

void WorldsDialog::createWorldDialog() {
    // Fetch templates synchronously with UI pump
    HttpRequest tReq;
    tReq.url = LocalServerUrl + "/api/templates";
    tReq.timeoutMs = PluginsTimeoutMs;
    HttpResponse tRes = Http::syncUi(tReq);
    auto templates = nlohmann::json::parse(tRes.body, nullptr, false);

    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("WorldsDialog", "New world").c_str(), m_owner,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("WorldsDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("WorldsDialog", "Create").c_str(), GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 380, -1);
    GtkUtil::addClass(gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT), "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_box_pack_start(GTK_BOX(area), grid, TRUE, TRUE, 0);

    GtkWidget *nameEntry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(nameEntry), I18n::tr("WorldsDialog", "New world").c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(nameEntry), TRUE);
    gtk_widget_set_hexpand(nameEntry, TRUE);

    GtkWidget *tplCombo = gtk_combo_box_text_new();
    std::vector<std::string> tplIds;
    if (templates.is_array()) {
        for (const auto &t : templates) {
            if (!t.is_object()) continue;
            std::string id = t.contains("id") ? (t["id"].is_string() ? t["id"].get<std::string>()
                                                                     : std::to_string(t["id"].get<int>()))
                                              : "";
            std::string nm = JsonUtil::get(t, "name", id);
            tplIds.push_back(id);
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(tplCombo), nm.c_str());
        }
    }
    if (!tplIds.empty()) gtk_combo_box_set_active(GTK_COMBO_BOX(tplCombo), 0);

    GtkWidget *typeCombo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(typeCombo), "3D");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(typeCombo), "2D");
    gtk_combo_box_set_active(GTK_COMBO_BOX(typeCombo), 0);

    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("WorldsDialog", "Name:")), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), nameEntry, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("WorldsDialog", "Template:")), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), tplCombo, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("WorldsDialog", "Type:")), 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), typeCombo, 1, 2, 1, 1);

    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(nameEntry);
    gtk_editable_select_region(GTK_EDITABLE(nameEntry), 0, -1);

    if (gtk_dialog_run(GTK_DIALOG(dlg)) != GTK_RESPONSE_ACCEPT) {
        gtk_widget_destroy(dlg);
        return;
    }

    std::string name = Util::trim(gtk_entry_get_text(GTK_ENTRY(nameEntry)));
    if (name.empty()) name = I18n::tr("WorldsDialog", "New world");
    int tIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(tplCombo));
    std::string tplId = (tIdx >= 0 && static_cast<size_t>(tIdx) < tplIds.size()) ? tplIds[static_cast<size_t>(tIdx)] : "";
    bool is2d = gtk_combo_box_get_active(GTK_COMBO_BOX(typeCombo)) == 1;
    gtk_widget_destroy(dlg);

    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/worlds?name=" + Util::urlEncode(name);
    if (!tplId.empty()) req.url += "&template=" + Util::urlEncode(tplId);
    if (is2d) req.url += "&platformer=1";
    req.timeoutMs = PluginsTimeoutMs;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        auto j = nlohmann::json::parse(res.body, nullptr, false);
        int id = j.is_object() ? JsonUtil::get(j, "id", 0) : 0;
        if (res.ok() && id > 0) loadWorlds(id, false);
    });
}

void WorldsDialog::importWorldsDialog() {
    auto files = GtkUtil::openFilesDialog(m_owner, I18n::tr("WorldsDialog", "Import worlds"),
                                          "KoGaMa worlds (*.kgmap *.kgm *.json *.bin)",
                                          {"*.kgmap", "*.kgm", "*.json", "*.bin"});
    if (files.empty()) return;

    int lastId = 0;
    for (const auto &f : files) {
        bool ok = false;
        std::string data = Util::readFile(f, &ok);
        if (!ok || data.empty()) continue;
        std::string base = fs::path(f).stem().string();
        HttpRequest req;
        req.method = "POST";
        req.url = LocalServerUrl + "/api/worlds/import?name=" + Util::urlEncode(base);
        if (!m_version.empty()) req.url += "&client=" + Util::urlEncode(m_version);
        req.contentType = "application/octet-stream";
        req.body = data;
        req.timeoutMs = 60000;
        HttpResponse res = Http::syncUi(req);
        auto j = nlohmann::json::parse(res.body, nullptr, false);
        int id = j.is_object() ? JsonUtil::get(j, "id", 0) : 0;
        if (res.ok() && id > 0) {
            lastId = id;
            findArchiveThumbnail(id, data);
        }
    }
    if (lastId > 0) loadWorlds(lastId, false);
}

void WorldsDialog::findArchiveThumbnail(int worldId, const std::string &data) {
    std::string sha = Util::sha256Hex(data);
    HttpRequest req;
    req.url = "https://cdn.openkogama.org/maps/v1/latest.json";
    req.timeoutMs = 10000;
    req.followRedirects = true;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, worldId, sha](HttpResponse res) {
        if (weak.expired() || !res.ok()) return;
        auto j = nlohmann::json::parse(res.body, nullptr, false);
        if (!j.is_object()) return;
        std::string build = JsonUtil::get(j, "build", "");
        if (build.empty()) return;
        std::string buildUrl = "https://cdn.openkogama.org/maps/v1/builds/" + build + "/";
        std::string hashesPath = (j.contains("hashes") && j["hashes"].is_object()) ? JsonUtil::get(j["hashes"], "path", "hashes/") : "hashes/";
        int prefix = (j.contains("hashes") && j["hashes"].is_object()) ? JsonUtil::get(j["hashes"], "prefix", 2) : 2;
        std::string imagesRel = (j.contains("images") && j["images"].is_object()) ? JsonUtil::get(j["images"], "path", "../../images/") : "../../images/";

        HttpRequest hReq;
        hReq.url = buildUrl + hashesPath + sha.substr(0, static_cast<size_t>(std::max(1, prefix))) + ".json";
        hReq.timeoutMs = 10000;
        hReq.followRedirects = true;

        Http::async(std::move(hReq), [this, weak, worldId, sha, buildUrl, imagesRel](HttpResponse hr) {
            if (weak.expired() || !hr.ok()) return;
            auto obj = nlohmann::json::parse(hr.body, nullptr, false);
            if (!obj.is_object() || !obj.contains(sha) || !obj[sha].is_array() || obj[sha].size() < 2) return;
            std::string imgId = obj[sha][1].is_string() ? obj[sha][1].get<std::string>()
                                                        : std::to_string(obj[sha][1].get<int64_t>());
            if (imgId.empty()) return;
            std::string imgBase = buildUrl;
            if (Util::startsWith(imagesRel, "../../")) {
                imgBase = "https://cdn.openkogama.org/maps/v1/" + imagesRel.substr(6);
            } else {
                imgBase += imagesRel;
            }
            if (!imgBase.empty() && imgBase.back() != '/') imgBase.push_back('/');
            downloadArchiveThumbnail(worldId, imgBase + imgId + ".jpg");
        });
    });
}

void WorldsDialog::setArchiveThumbnail(int worldId, const std::string &thumbnailUrl) {
    if (worldId > 0 && !thumbnailUrl.empty()) downloadArchiveThumbnail(worldId, thumbnailUrl);
}

void WorldsDialog::chooseWorldPicture(int worldId) {
    auto files = GtkUtil::openFilesDialog(
        m_owner, I18n::tr("WorldsDialog", "Set picture"),
        "Images (*.png *.jpg *.jpeg *.bmp *.webp)",
        {"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.webp"});
    if (files.empty()) return;
    bool ok = false;
    std::string raw = Util::readFile(files.front(), &ok);
    auto pb = ok ? ImageUtil::decodeAny(raw) : nullptr;
    if (!pb) {
        GtkUtil::warningBox(m_owner, I18n::tr("WorldsDialog", "Set picture"),
                            I18n::tr("WorldsDialog", "Could not open this picture."));
        return;
    }
    int w = gdk_pixbuf_get_width(pb.get());
    int h = gdk_pixbuf_get_height(pb.get());
    if (w > 800 && w > 0 && h > 0) {
        int nh = std::max(1, h * 800 / w);
        pb.reset(gdk_pixbuf_scale_simple(pb.get(), 800, nh, GDK_INTERP_BILINEAR));
    }
    uploadWorldThumbnail(worldId, pb.get());
}

void WorldsDialog::uploadWorldThumbnail(int worldId, GdkPixbuf *pb) {
    if (!pb) return;
    std::string png = ImageUtil::encodePng(pb);
    if (png.empty()) return;

    HttpRequest up;
    up.method = "POST";
    up.url = LocalServerUrl + "/api/worlds/thumbnail?id=" + std::to_string(worldId);
    up.contentType = "image/png";
    up.body = std::move(png);
    up.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(up), [this, weak, worldId](HttpResponse ur) {
        if (weak.expired() || !ur.ok()) return;
        int idx = m_worldsGrid->findById(worldId);
        if (idx >= 0) m_worldsGrid->item(static_cast<size_t>(idx)).rawData.clear();
        loadWorldThumbnail(worldId);
    });
}

void WorldsDialog::downloadArchiveThumbnail(int worldId, const std::string &url) {
    if (!Links::fromArchive(url)) return;
    HttpRequest req;
    req.url = url;
    req.timeoutMs = 10000;
    req.followRedirects = true;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, worldId](HttpResponse res) {
        if (weak.expired() || !res.ok() || res.body.empty()) return;
        auto pb = ImageUtil::decodeAny(res.body);
        if (pb) uploadWorldThumbnail(worldId, pb.get());
    });
}

void WorldsDialog::exportSelectedWorlds() {
    auto sel = m_worldsGrid->selectedIndices();
    if (sel.empty()) return;
    std::vector<std::pair<int, std::string>> items;
    for (size_t i : sel) items.emplace_back(m_worldsGrid->item(i).id, m_worldsGrid->item(i).title);
    exportBatch("/api/worlds/export", items, ".kgmap");
}

void WorldsDialog::renameWorld(int worldId, const std::string &newName) {
    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/worlds/rename?id=" + std::to_string(worldId) +
              "&name=" + Util::urlEncode(newName);
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, worldId, newName](HttpResponse res) {
        if (weak.expired()) return;
        if (res.ok()) {
            int idx = m_worldsGrid->findById(worldId);
            if (idx >= 0) m_worldsGrid->setItemTitle(static_cast<size_t>(idx), newName);
            updateWorldActions();
        } else {
            loadWorlds(worldId, false);
        }
    });
}

void WorldsDialog::togglePlatformer(int worldId, bool on) {
    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/worlds/platformer?id=" + std::to_string(worldId) +
              "&on=" + (on ? "1" : "0");
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, worldId](HttpResponse) {
        if (!weak.expired()) loadWorlds(worldId, false);
    });
}

void WorldsDialog::deleteSelectedWorlds() {
    auto sel = m_worldsGrid->selectedIndices();
    if (sel.empty()) return;
    std::string msg = (sel.size() == 1)
                          ? I18n::fmt(I18n::tr("WorldsDialog", "Delete \"%1\"?"), m_worldsGrid->item(sel[0]).title)
                          : I18n::trn("WorldsDialog", "Delete %n world(s)?", static_cast<int>(sel.size()));
    if (!GtkUtil::questionBox(m_owner, I18n::tr("WorldsDialog", "Delete"), msg,
                              I18n::tr("WorldsDialog", "Delete"), I18n::tr("WorldsDialog", "Cancel"), false)) {
        return;
    }
    std::vector<int> ids;
    for (size_t i : sel) {
        int id = m_worldsGrid->item(i).id;
        ids.push_back(id);
        Settings::removeWorldPublishedDate(id);
    }
    deleteBatch("/api/worlds/delete", ids, [this]() { loadWorlds(0, false); });
}

void WorldsDialog::hostSelectedWorld() {
    auto sel = m_worldsGrid->selectedIndices();
    if (sel.size() != 1) return;
    int id = m_worldsGrid->item(sel[0]).id;
    std::string name = m_worldsGrid->item(sel[0]).title;
    auto client = launch(guestMode(), id);
    if (client && onHostRequested) onHostRequested(id, name, client);
}

void WorldsDialog::showWorldMenu(int idx, GdkEventButton *event) {
    auto sel = m_worldsGrid->selectedIndices();
    if (sel.empty() || idx < 0) return;

    GtkWidget *menu = gtk_menu_new();
    if (sel.size() == 1) {
        const auto &it = m_worldsGrid->item(sel[0]);
        int id = it.id;
        bool plat = it.platformer;
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Play"),
                             [this, id]() { launch("play", id); }, gtk_widget_get_sensitive(m_playBtn));
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Build"),
                             [this, id]() { launch("edit", id); }, gtk_widget_get_sensitive(m_buildBtn));
        GtkUtil::addMenuSeparator(menu);
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Export..."), [this]() { exportSelectedWorlds(); });
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Set picture..."), [this, id]() {
            chooseWorldPicture(id);
        });
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Rename"), [this, sel]() {
            m_worldsGrid->beginRename(sel[0]);
        });
        GtkUtil::addMenuItem(menu, plat ? I18n::tr("WorldsDialog", "Switch to 3D")
                                        : I18n::tr("WorldsDialog", "Switch to 2D"),
                             [this, id, plat]() { togglePlatformer(id, !plat); });
        GtkUtil::addMenuSeparator(menu);
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Delete..."), [this]() { deleteSelectedWorlds(); });
    } else {
        int n = static_cast<int>(sel.size());
        GtkUtil::addMenuItem(menu, I18n::trn("WorldsDialog", "Export %n world(s)...", n),
                             [this]() { exportSelectedWorlds(); });
        GtkUtil::addMenuItem(menu, I18n::trn("WorldsDialog", "Delete %n world(s)", n),
                             [this]() { deleteSelectedWorlds(); });
    }
    GtkUtil::popupMenu(menu, event);
}

// =========================================================================
// TAB 2: AVATARS
// =========================================================================

void WorldsDialog::buildAvatarsTab() {
    m_avatarsTab = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(m_avatarsTab, 8);
    GtkWidget *local = m_avatarsTab;

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_avatarSearch = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_avatarSearch), I18n::tr("WorldsDialog", "Search avatars...").c_str());
    GtkWidget *impBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "Import..."));
    gtk_box_pack_start(GTK_BOX(toolbar), m_avatarSearch, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), impBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(local), toolbar, FALSE, FALSE, 0);

    m_avatarStatus = GtkUtil::makeLabel("", true);
    GtkUtil::addClass(m_avatarStatus, "muted");
    gtk_widget_set_no_show_all(m_avatarStatus, TRUE);
    gtk_box_pack_start(GTK_BOX(local), m_avatarStatus, FALSE, FALSE, 0);

    m_avatarsGrid = std::make_unique<TileGrid>(TileGrid::SquareTileW, TileGrid::SquareTileH, true);
    gtk_box_pack_start(GTK_BOX(local), m_avatarsGrid->widget(), TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(local), GtkUtil::makeSeparator(), FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_selectedAvatarLbl = GtkUtil::makeLabel("");
    m_moreAvatarBtn = GtkUtil::makeFlatIconButton("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", I18n::tr("WorldsDialog", "More"));
    m_editAvatarBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "&Edit"), false, 96);
    m_useAvatarBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "&Use"), true, 96);

    gtk_box_pack_start(GTK_BOX(actions), m_selectedAvatarLbl, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_useAvatarBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_editAvatarBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_moreAvatarBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(local), actions, FALSE, FALSE, 0);

    g_signal_connect(m_avatarSearch, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer d) {
        static_cast<WorldsDialog *>(d)->filterAvatars();
    }), this);
    g_signal_connect(impBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<WorldsDialog *>(d)->importAvatarsDialog();
    }), this);
    g_signal_connect(m_useAvatarBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<WorldsDialog *>(d)->useSelectedAvatar();
    }), this);
    g_signal_connect(m_editAvatarBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<WorldsDialog *>(d)->editSelectedAvatar();
    }), this);
    g_signal_connect(m_moreAvatarBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<WorldsDialog *>(d);
        self->showAvatarMenu(self->m_avatarsGrid->currentIndex(), nullptr);
    }), this);

    m_avatarsGrid->onSelectionChanged = [this]() { updateAvatarActions(); };
    m_avatarsGrid->onItemActivated = [this](size_t) { useSelectedAvatar(); };
    m_avatarsGrid->onContextMenu = [this](int idx, GdkEventButton *ev) { showAvatarMenu(idx, ev); };
    m_avatarsGrid->onItemRenamed = [this](size_t idx, const std::string &name) {
        renameAvatar(m_avatarsGrid->item(idx).id, name);
    };
    m_avatarsGrid->onDeletePressed = [this]() { deleteSelectedAvatars(); };
    m_avatarsGrid->onRefreshPressed = [this]() { loadAvatars(0, true); };
}

void WorldsDialog::showAvatars(int select) {
    loadAvatars(select > 0 ? select : 0, false);
}

void WorldsDialog::loadAvatars(int selectId, bool refreshPictures) {
    int prevSelected = selectId;
    if (prevSelected <= 0 && m_avatarsGrid->currentIndex() >= 0) {
        prevSelected = m_avatarsGrid->item(static_cast<size_t>(m_avatarsGrid->currentIndex())).id;
    }

    HttpRequest req;
    req.url = LocalServerUrl + "/api/avatars";
    req.timeoutMs = ApiTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, prevSelected, refreshPictures](HttpResponse res) {
        if (weak.expired()) return;
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!res.ok() || !arr.is_array()) return;

        std::unordered_map<int, PixbufPtr> oldPix;
        if (!refreshPictures) {
            for (size_t i = 0; i < m_avatarsGrid->count(); ++i) {
                auto &it = m_avatarsGrid->item(i);
                if (!it.rawData.empty() && it.pixbuf) oldPix[it.id] = refPixbuf(it.pixbuf.get());
            }
        }

        ++m_avatarGen;
        m_pendingAvatars.clear();
        m_avatarsGrid->clear();
        auto ph = ImageUtil::placeholder(TileGrid::SquareImageW, TileGrid::SquareImageH, Theme::dark());

        for (const auto &a : arr) {
            if (!a.is_object()) continue;
            int id = JsonUtil::get(a, "id", 0);
            std::string name = Util::trim(JsonUtil::get(a, "name", ""));
            if (name.empty()) name = I18n::fmt(I18n::tr("WorldsDialog", "Avatar %1"), std::to_string(id));
            bool active = JsonUtil::get(a, "active", false);

            TileItem it;
            it.id = id;
            it.key = std::to_string(id);
            it.title = name;
            it.badge = active;
            it.tooltip = I18n::tr("WorldsDialog", "No picture yet, take one with the camera in the avatar editor");
            auto oit = oldPix.find(id);
            if (oit != oldPix.end()) {
                it.pixbuf = std::move(oit->second);
                it.rawData = "1";
                it.tooltip.clear();
            } else {
                it.pixbuf = refPixbuf(ph.get());
            }
            m_avatarsGrid->addItem(std::move(it));
            if (oit == oldPix.end()) loadAvatarPicture(id);
        }

        m_avatarsGrid->rebuildLayout();
        if (prevSelected > 0) m_avatarsGrid->selectById(prevSelected, true);
        else if (m_avatarsGrid->count() > 0) m_avatarsGrid->selectIndex(0);
        filterAvatars();
        updateAvatarActions();
    });
}

void WorldsDialog::loadAvatarPicture(int avatarId) {
    HttpRequest req;
    req.url = LocalServerUrl + "/images/1/" + std::to_string(avatarId) + ".png?v=" + std::to_string(Util::nowSec());
    req.timeoutMs = ApiTimeoutMs;
    req.followRedirects = false;

    int gen = m_avatarGen;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, gen, avatarId](HttpResponse res) {
        if (weak.expired() || gen != m_avatarGen) return;
        if (res.ok() && !res.body.empty()) {
            if (auto dec = ImageUtil::decodeAny(res.body)) {
                if (auto cov = ImageUtil::coverScale(dec.get(), TileGrid::SquareImageW, TileGrid::SquareImageH)) {
                    int idx = m_avatarsGrid->findById(avatarId);
                    if (idx >= 0) {
                        m_avatarsGrid->item(static_cast<size_t>(idx)).rawData = "1";
                        m_avatarsGrid->setItemTooltip(static_cast<size_t>(idx), "");
                        m_avatarsGrid->setItemPixbuf(static_cast<size_t>(idx), std::move(cov));
                    }
                    return;
                }
            }
        }
        m_pendingAvatars.push_back(avatarId);
        pumpAvatarPreviews();
    });
}

void WorldsDialog::pumpAvatarPreviews() {
    while (m_activeAvatars < MaxConcurrentModels && !m_pendingAvatars.empty()) {
        int avatarId = m_pendingAvatars.front();
        m_pendingAvatars.pop_front();
        ++m_activeAvatars;

        HttpRequest req;
        req.url = LocalServerUrl + "/api/avatars/export?id=" + std::to_string(avatarId);
        req.timeoutMs = ApiTimeoutMs;
        int gen = m_avatarGen;
        bool dark = Theme::dark();
        std::weak_ptr<bool> weak = m_alive;

        Http::async(std::move(req), [this, weak, gen, avatarId, dark](HttpResponse res) {
            if (weak.expired()) return;
            if (gen != m_avatarGen || !res.ok() || res.body.empty()) {
                m_activeAvatars = std::max(0, m_activeAvatars - 1);
                pumpAvatarPreviews();
                return;
            }
            std::string jsonBody = std::move(res.body);
            std::thread([this, weak, gen, avatarId, dark, jsonBody = std::move(jsonBody)]() {
                auto buf = ModelPreview::renderAvatarRgba(jsonBody, TileGrid::SquareImageW, TileGrid::SquareImageH);
                Util::postToMain([this, weak, gen, avatarId, dark, buf = std::move(buf)]() {
                    if (weak.expired()) return;
                    m_activeAvatars = std::max(0, m_activeAvatars - 1);
                    if (gen == m_avatarGen && !buf.empty()) {
                        if (auto fg = ImageUtil::fromRgba(buf.rgba, buf.width, buf.height)) {
                            if (auto comp = ImageUtil::compositeOverBackdrop(fg.get(), TileGrid::SquareImageW, TileGrid::SquareImageH, dark)) {
                                int idx = m_avatarsGrid->findById(avatarId);
                                if (idx >= 0) {
                                    m_avatarsGrid->item(static_cast<size_t>(idx)).rawData = "1";
                                    m_avatarsGrid->setItemTooltip(static_cast<size_t>(idx), "");
                                    m_avatarsGrid->setItemPixbuf(static_cast<size_t>(idx), std::move(comp));
                                }
                            }
                        }
                    }
                    pumpAvatarPreviews();
                });
            }).detach();
        });
    }
}

void WorldsDialog::filterAvatars() {
    std::string q = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_avatarSearch)));
    for (size_t i = 0; i < m_avatarsGrid->count(); ++i) {
        bool match = q.empty() || Util::containsI(m_avatarsGrid->item(i).title, q);
        m_avatarsGrid->setItemVisible(i, match);
    }
    m_avatarsGrid->rebuildLayout();
    if (m_avatarsGrid->count() > 0 && m_avatarsGrid->visibleCount() == 0) {
        gtk_label_set_text(GTK_LABEL(m_avatarStatus), I18n::tr("WorldsDialog", "No avatars match your search.").c_str());
        gtk_widget_show(m_avatarStatus);
    } else {
        gtk_widget_hide(m_avatarStatus);
    }
    updateAvatarActions();
}

void WorldsDialog::updateAvatarActions() {
    auto sel = m_avatarsGrid->selectedIndices();
    gtk_widget_set_sensitive(m_moreAvatarBtn, sel.empty() ? FALSE : TRUE);
    gtk_widget_set_sensitive(m_editAvatarBtn, (m_hasAvatarEditor && sel.size() <= 1) ? TRUE : FALSE);
    gtk_widget_set_tooltip_text(
        m_editAvatarBtn,
        m_hasAvatarEditor ? nullptr : I18n::tr("WorldsDialog", "This game version has no avatar editor").c_str());

    if (sel.empty()) {
        gtk_label_set_text(GTK_LABEL(m_selectedAvatarLbl), "");
        gtk_widget_set_sensitive(m_useAvatarBtn, FALSE);
    } else if (sel.size() == 1) {
        const auto &it = m_avatarsGrid->item(sel[0]);
        gtk_label_set_text(GTK_LABEL(m_selectedAvatarLbl), it.title.c_str());
        gtk_widget_set_sensitive(m_useAvatarBtn, it.badge ? FALSE : TRUE);
    } else {
        gtk_label_set_text(GTK_LABEL(m_selectedAvatarLbl),
                           I18n::trn("WorldsDialog", "%n avatars selected", static_cast<int>(sel.size())).c_str());
        gtk_widget_set_sensitive(m_useAvatarBtn, FALSE);
    }
}

void WorldsDialog::useSelectedAvatar() {
    auto sel = m_avatarsGrid->selectedIndices();
    if (sel.size() != 1) return;
    int id = m_avatarsGrid->item(sel[0]).id;
    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/avatars/active?id=" + std::to_string(id);
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, id](HttpResponse res) {
        if (weak.expired() || !res.ok()) return;
        PlayerProfile::refresh();
        loadAvatars(id, false);
    });
}

void WorldsDialog::editSelectedAvatar() {
    if (!m_hasAvatarEditor) return;
    auto sel = m_avatarsGrid->selectedIndices();
    if (sel.empty() || m_avatarsGrid->item(sel[0]).badge) {
        launch("avatar", 0);
        return;
    }
    int id = m_avatarsGrid->item(sel[0]).id;
    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/avatars/active?id=" + std::to_string(id);
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, id](HttpResponse res) {
        if (weak.expired() || !res.ok()) return;
        PlayerProfile::refresh();
        loadAvatars(id, false);
        launch("avatar", 0);
    });
}

void WorldsDialog::importAvatarsDialog() {
    auto files = GtkUtil::openFilesDialog(m_owner, I18n::tr("WorldsDialog", "Import avatars"),
                                          "KoGaMa avatars (*.kgavatar *.json *.bin)",
                                          {"*.kgavatar", "*.json", "*.bin"});
    if (files.empty()) return;
    int lastId = 0;
    for (const auto &f : files) {
        bool ok = false;
        std::string data = Util::readFile(f, &ok);
        if (!ok || data.empty()) continue;
        HttpRequest req;
        req.method = "POST";
        req.url = LocalServerUrl + "/api/avatars/import";
        req.contentType = "application/json";
        req.body = data;
        req.timeoutMs = 30000;
        HttpResponse res = Http::syncUi(req);
        auto j = nlohmann::json::parse(res.body, nullptr, false);
        int id = j.is_object() ? JsonUtil::get(j, "id", 0) : 0;
        if (res.ok() && id > 0) lastId = id;
    }
    if (lastId > 0) loadAvatars(lastId, false);
}

void WorldsDialog::exportSelectedAvatars() {
    auto sel = m_avatarsGrid->selectedIndices();
    if (sel.empty()) return;
    std::vector<std::pair<int, std::string>> items;
    for (size_t i : sel) items.emplace_back(m_avatarsGrid->item(i).id, m_avatarsGrid->item(i).title);
    exportBatch("/api/avatars/export", items, ".kgavatar");
}

void WorldsDialog::renameAvatar(int avatarId, const std::string &newName) {
    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/avatars/rename?id=" + std::to_string(avatarId) +
              "&name=" + Util::urlEncode(newName);
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, avatarId, newName](HttpResponse res) {
        if (weak.expired()) return;
        if (res.ok()) {
            int idx = m_avatarsGrid->findById(avatarId);
            if (idx >= 0) m_avatarsGrid->setItemTitle(static_cast<size_t>(idx), newName);
            updateAvatarActions();
        } else {
            loadAvatars(avatarId, false);
        }
    });
}

void WorldsDialog::deleteSelectedAvatars() {
    auto sel = m_avatarsGrid->selectedIndices();
    if (sel.empty()) return;
    std::vector<int> ids;
    bool skippedActive = false;
    for (size_t i : sel) {
        if (m_avatarsGrid->item(i).badge) { skippedActive = true; continue; }
        ids.push_back(m_avatarsGrid->item(i).id);
    }
    if (ids.empty()) {
        GtkUtil::infoBox(m_owner, I18n::tr("WorldsDialog", "Delete"),
                         I18n::tr("WorldsDialog", "You are using this avatar. Use another one first, then delete this one."));
        return;
    }
    std::string msg = I18n::trn("WorldsDialog", "Delete %n avatar(s)?", static_cast<int>(ids.size()));
    if (skippedActive) msg += "\n" + I18n::tr("WorldsDialog", "Your currently active avatar will be kept.");
    if (!GtkUtil::questionBox(m_owner, I18n::tr("WorldsDialog", "Delete"), msg,
                              I18n::tr("WorldsDialog", "Delete"), I18n::tr("WorldsDialog", "Cancel"), false)) {
        return;
    }
    deleteBatch("/api/avatars/delete", ids, [this]() { loadAvatars(0, false); });
}

void WorldsDialog::showAvatarMenu(int idx, GdkEventButton *event) {
    auto sel = m_avatarsGrid->selectedIndices();
    if (sel.empty() || idx < 0) return;

    GtkWidget *menu = gtk_menu_new();
    if (sel.size() == 1) {
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Use"),
                             [this]() { useSelectedAvatar(); }, !m_avatarsGrid->item(sel[0]).badge);
        GtkUtil::addMenuSeparator(menu);
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Export..."), [this]() { exportSelectedAvatars(); });
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Rename"), [this, sel]() {
            m_avatarsGrid->beginRename(sel[0]);
        });
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Delete"), [this]() { deleteSelectedAvatars(); });
    } else {
        int n = static_cast<int>(sel.size());
        GtkUtil::addMenuItem(menu, I18n::trn("WorldsDialog", "Export %n avatar(s)...", n),
                             [this]() { exportSelectedAvatars(); });
        GtkUtil::addMenuItem(menu, I18n::trn("WorldsDialog", "Delete %n avatar(s)", n),
                             [this]() { deleteSelectedAvatars(); });
    }
    GtkUtil::popupMenu(menu, event);
}

// =========================================================================
// TAB 3: INVENTORY
// =========================================================================

void WorldsDialog::buildInventoryTab() {
    m_inventoryTab = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(m_inventoryTab, 8);
    GtkWidget *local = m_inventoryTab;

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_invSearch = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_invSearch), I18n::tr("WorldsDialog", "Search inventory...").c_str());
    GtkWidget *impBtn = GtkUtil::makeButton(I18n::tr("WorldsDialog", "Import..."));
    gtk_box_pack_start(GTK_BOX(toolbar), m_invSearch, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), impBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(local), toolbar, FALSE, FALSE, 0);

    m_invStatus = GtkUtil::makeLabel("", true);
    GtkUtil::addClass(m_invStatus, "muted");
    gtk_widget_set_no_show_all(m_invStatus, TRUE);
    gtk_box_pack_start(GTK_BOX(local), m_invStatus, FALSE, FALSE, 0);

    m_invGrid = std::make_unique<TileGrid>(TileGrid::SquareTileW, TileGrid::SquareTileH, true);
    gtk_box_pack_start(GTK_BOX(local), m_invGrid->widget(), TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(local), GtkUtil::makeSeparator(), FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_selectedItemLbl = GtkUtil::makeLabel("");
    m_selectedItemDetail = GtkUtil::makeLabel("");
    GtkUtil::addClass(m_selectedItemDetail, "muted");
    m_moreItemBtn = GtkUtil::makeFlatIconButton("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", I18n::tr("WorldsDialog", "More"));

    gtk_box_pack_start(GTK_BOX(actions), m_selectedItemLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), m_selectedItemDetail, TRUE, TRUE, 6);
    gtk_box_pack_end(GTK_BOX(actions), m_moreItemBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(local), actions, FALSE, FALSE, 0);

    g_signal_connect(m_invSearch, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer d) {
        static_cast<WorldsDialog *>(d)->filterInventory();
    }), this);
    g_signal_connect(impBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<WorldsDialog *>(d)->importModelsDialog();
    }), this);
    g_signal_connect(m_moreItemBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<WorldsDialog *>(d);
        self->showItemMenu(self->m_invGrid->currentIndex(), nullptr);
    }), this);

    m_invGrid->onSelectionChanged = [this]() { updateInventoryActions(); };
    m_invGrid->onContextMenu = [this](int idx, GdkEventButton *ev) { showItemMenu(idx, ev); };
    m_invGrid->onItemRenamed = [this](size_t idx, const std::string &name) {
        renameItem(m_invGrid->item(idx).id, name);
    };
    m_invGrid->onDeletePressed = [this]() { deleteSelectedItems(); };
    m_invGrid->onRefreshPressed = [this]() { loadInventory(0, true); };
}

void WorldsDialog::showInventory(int select) {
    loadInventory(select > 0 ? select : 0, false);
}

void WorldsDialog::loadInventory(int selectId, bool refreshPictures) {
    int prevSelected = selectId;
    if (prevSelected <= 0 && m_invGrid->currentIndex() >= 0) {
        prevSelected = m_invGrid->item(static_cast<size_t>(m_invGrid->currentIndex())).id;
    }

    HttpRequest req;
    req.url = LocalServerUrl + "/api/inventory";
    req.timeoutMs = ApiTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, prevSelected, refreshPictures](HttpResponse res) {
        if (weak.expired()) return;
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!res.ok() || !arr.is_array()) return;

        std::unordered_map<int, std::pair<PixbufPtr, std::string>> oldCache;
        if (!refreshPictures) {
            for (size_t i = 0; i < m_invGrid->count(); ++i) {
                auto &it = m_invGrid->item(i);
                if (!it.rawData.empty() && it.pixbuf) {
                    oldCache[it.id] = {refPixbuf(it.pixbuf.get()), it.rawData};
                }
            }
        }

        ++m_invGen;
        m_pendingModels.clear();
        m_itemCategories.clear();
        m_invGrid->clear();
        auto ph = ImageUtil::placeholder(TileGrid::SquareImageW, TileGrid::SquareImageH, Theme::dark());

        for (const auto &m : arr) {
            if (!m.is_object()) continue;
            int id = JsonUtil::get(m, "id", 0);
            m_itemCategories[id] = JsonUtil::get(m, "category", 0);
            std::string name = Util::trim(JsonUtil::get(m, "name", ""));
            if (name.empty() || name == "CubeModel") {
                name = I18n::fmt(I18n::tr("WorldsDialog", "Model %1"), std::to_string(id));
            }
            TileItem it;
            it.id = id;
            it.key = std::to_string(id);
            it.title = name;
            auto oit = oldCache.find(id);
            if (oit != oldCache.end()) {
                it.pixbuf = std::move(oit->second.first);
                it.rawData = std::move(oit->second.second);
            } else {
                it.pixbuf = refPixbuf(ph.get());
                m_pendingModels.push_back(id);
            }
            m_invGrid->addItem(std::move(it));
        }

        m_invGrid->rebuildLayout();
        if (prevSelected > 0) m_invGrid->selectById(prevSelected, true);
        else if (m_invGrid->count() > 0) m_invGrid->selectIndex(0);
        filterInventory();
        updateInventoryActions();
        pumpInventoryPreviews();
    });
}

void WorldsDialog::pumpInventoryPreviews() {
    while (m_activeModels < MaxConcurrentModels && !m_pendingModels.empty()) {
        int itemId = m_pendingModels.front();
        m_pendingModels.pop_front();
        ++m_activeModels;

        HttpRequest req;
        req.url = LocalServerUrl + "/api/inventory/model?id=" + std::to_string(itemId);
        req.timeoutMs = ApiTimeoutMs;
        int gen = m_invGen;
        bool dark = Theme::dark();
        std::weak_ptr<bool> weak = m_alive;

        Http::async(std::move(req), [this, weak, gen, itemId, dark](HttpResponse res) {
            if (weak.expired()) return;
            if (gen != m_invGen || !res.ok() || res.body.empty()) {
                m_activeModels = std::max(0, m_activeModels - 1);
                pumpInventoryPreviews();
                return;
            }
            std::string modelData = std::move(res.body);
            std::thread([this, weak, gen, itemId, dark, modelData = std::move(modelData)]() {
                auto buf = ModelPreview::renderRgba(modelData, TileGrid::SquareImageW, TileGrid::SquareImageH);
                Util::postToMain([this, weak, gen, itemId, dark, modelData = std::move(modelData), buf = std::move(buf)]() {
                    if (weak.expired()) return;
                    m_activeModels = std::max(0, m_activeModels - 1);
                    if (gen == m_invGen) {
                        int idx = m_invGrid->findById(itemId);
                        if (idx >= 0) {
                            m_invGrid->item(static_cast<size_t>(idx)).rawData = modelData;
                            if (!buf.empty()) {
                                if (auto fg = ImageUtil::fromRgba(buf.rgba, buf.width, buf.height)) {
                                    if (auto comp = ImageUtil::compositeOverBackdrop(fg.get(), TileGrid::SquareImageW, TileGrid::SquareImageH, dark)) {
                                        m_invGrid->setItemPixbuf(static_cast<size_t>(idx), std::move(comp));
                                    }
                                }
                            }
                            if (m_invGrid->currentIndex() == idx) updateInventoryActions();
                        }
                    }
                    pumpInventoryPreviews();
                });
            }).detach();
        });
    }
}

void WorldsDialog::filterInventory() {
    std::string q = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_invSearch)));
    for (size_t i = 0; i < m_invGrid->count(); ++i) {
        bool match = q.empty() || Util::containsI(m_invGrid->item(i).title, q);
        m_invGrid->setItemVisible(i, match);
    }
    m_invGrid->rebuildLayout();
    if (m_invGrid->count() > 0 && m_invGrid->visibleCount() == 0) {
        gtk_label_set_text(GTK_LABEL(m_invStatus), I18n::tr("WorldsDialog", "No items match your search.").c_str());
        gtk_widget_show(m_invStatus);
    } else {
        gtk_widget_hide(m_invStatus);
    }
    updateInventoryActions();
}

void WorldsDialog::updateInventoryActions() {
    auto sel = m_invGrid->selectedIndices();
    gtk_widget_set_sensitive(m_moreItemBtn, sel.empty() ? FALSE : TRUE);
    if (sel.empty()) {
        gtk_label_set_text(GTK_LABEL(m_selectedItemLbl), "");
        gtk_label_set_text(GTK_LABEL(m_selectedItemDetail), "");
    } else if (sel.size() == 1) {
        const auto &it = m_invGrid->item(sel[0]);
        gtk_label_set_text(GTK_LABEL(m_selectedItemLbl), it.title.c_str());
        int cubes = it.rawData.empty() ? 0 : ModelPreview::cubeCount(it.rawData);
        if (cubes > 0) {
            std::string det = I18n::fmt(
                I18n::tr("WorldsDialog", "%1 cubes, scale %2"),
                Util::formatInt(cubes), formatScaleNum(ModelPreview::scale(it.rawData)));
            gtk_label_set_text(GTK_LABEL(m_selectedItemDetail), det.c_str());
        } else {
            gtk_label_set_text(GTK_LABEL(m_selectedItemDetail), "");
        }
    } else {
        gtk_label_set_text(GTK_LABEL(m_selectedItemLbl),
                           I18n::trn("WorldsDialog", "%n items selected", static_cast<int>(sel.size())).c_str());
        gtk_label_set_text(GTK_LABEL(m_selectedItemDetail), "");
    }
}

std::optional<std::string> WorldsDialog::askScaleDialog(const std::string &initial) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("WorldsDialog", "Model scale").c_str(), m_owner,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("WorldsDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("WorldsDialog", "OK").c_str(), GTK_RESPONSE_OK,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 340, -1);
    GtkUtil::addClass(gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK), "primary");

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 8);

    GtkWidget *combo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), "Small (0.125)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), "Medium (0.25)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), "Large (0.5)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), "Custom");

    GtkWidget *customEntry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(customEntry), initial.c_str());

    int initIdx = (initial == "0.125") ? 0 : (initial == "0.25" ? 1 : (initial == "0.5" ? 2 : 3));
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), initIdx);
    gtk_widget_set_sensitive(customEntry, initIdx == 3 ? TRUE : FALSE);

    g_signal_connect(combo, "changed", G_CALLBACK(+[](GtkComboBox *c, gpointer entry) {
        gtk_widget_set_sensitive(GTK_WIDGET(entry), gtk_combo_box_get_active(c) == 3 ? TRUE : FALSE);
    }), customEntry);

    gtk_box_pack_start(GTK_BOX(area), GtkUtil::makeLabel(I18n::tr("WorldsDialog", "Choose model scale:")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), customEntry, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    std::optional<std::string> out;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
        if (idx == 0) out = "0.125";
        else if (idx == 1) out = "0.25";
        else if (idx == 2) out = "0.5";
        else {
            std::string s = Util::replaceAll(Util::trim(gtk_entry_get_text(GTK_ENTRY(customEntry))), ",", ".");
            double v = std::atof(s.c_str());
            if (v > 0.0 && v <= 100.0) out = s;
        }
    }
    gtk_widget_destroy(dlg);
    return out;
}

void WorldsDialog::importModelsDialog() {
    auto files = GtkUtil::openFilesDialog(m_owner, I18n::tr("WorldsDialog", "Import models and items"),
                                          "Models and items (*.kgmodel *.kgitem *.kscubes *.json *.bin)",
                                          {"*.kgmodel", "*.kgitem", "*.kscubes", "*.json", "*.bin"});
    if (files.empty()) return;

    int lastId = 0;
    std::vector<std::string> unscaled;
    for (const auto &f : files) {
        bool ok = false;
        std::string data = Util::readFile(f, &ok);
        if (!ok || data.empty()) continue;
        HttpRequest req;
        req.method = "POST";
        req.url = LocalServerUrl + "/api/inventory/import?name=" + Util::urlEncode(fs::path(f).stem().string());
        req.contentType = "application/octet-stream";
        req.body = data;
        req.timeoutMs = 30000;
        HttpResponse res = Http::syncUi(req);
        auto j = nlohmann::json::parse(res.body, nullptr, false);
        if (j.is_object() && JsonUtil::get(j, "needsScale", false)) {
            unscaled.push_back(f);
        } else if (res.ok() && j.is_object() && JsonUtil::get(j, "id", 0) > 0) {
            lastId = JsonUtil::get(j, "id", 0);
        }
    }

    if (!unscaled.empty()) {
        if (auto sc = askScaleDialog("0.25")) {
            for (const auto &f : unscaled) {
                bool ok = false;
                std::string data = Util::readFile(f, &ok);
                if (!ok || data.empty()) continue;
                HttpRequest req;
                req.method = "POST";
                req.url = LocalServerUrl + "/api/inventory/import?name=" + Util::urlEncode(fs::path(f).stem().string()) +
                          "&scale=" + Util::urlEncode(*sc);
                req.contentType = "application/octet-stream";
                req.body = data;
                req.timeoutMs = 30000;
                HttpResponse res = Http::syncUi(req);
                auto j = nlohmann::json::parse(res.body, nullptr, false);
                if (res.ok() && j.is_object() && JsonUtil::get(j, "id", 0) > 0) lastId = JsonUtil::get(j, "id", 0);
            }
        }
    }
    if (lastId > 0) loadInventory(lastId, false);
}

void WorldsDialog::scaleSelectedItem() {
    auto sel = m_invGrid->selectedIndices();
    if (sel.size() != 1) return;
    auto &it = m_invGrid->item(sel[0]);
    if (it.rawData.empty()) {
        GtkUtil::infoBox(m_owner, I18n::tr("WorldsDialog", "Scale"),
                         I18n::tr("WorldsDialog", "Only models have a scale."));
        return;
    }
    auto sc = askScaleDialog(formatScaleNum(ModelPreview::scale(it.rawData)));
    if (!sc) return;
    int id = it.id;
    it.rawData.clear();

    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/inventory/scale?id=" + std::to_string(id) + "&scale=" + Util::urlEncode(*sc);
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, id](HttpResponse) {
        if (!weak.expired()) loadInventory(id, true);
    });
}

void WorldsDialog::exportSelectedItems() {
    auto sel = m_invGrid->selectedIndices();
    if (sel.empty()) return;
    std::vector<std::pair<int, std::string>> items;
    for (size_t i : sel) items.emplace_back(m_invGrid->item(i).id, m_invGrid->item(i).title);
    std::string ext = ".kgmodel";
    if (items.size() == 1) {
        int cat = m_itemCategories[items[0].first];
        if (cat == 7 || cat == 8) ext = ".kgitem";
    }
    exportBatch("/api/inventory/model", items, ext);
}

void WorldsDialog::renameItem(int itemId, const std::string &newName) {
    HttpRequest req;
    req.method = "POST";
    req.url = LocalServerUrl + "/api/inventory/rename?id=" + std::to_string(itemId) +
              "&name=" + Util::urlEncode(newName);
    req.timeoutMs = ApiTimeoutMs;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, itemId, newName](HttpResponse res) {
        if (weak.expired()) return;
        if (res.ok()) {
            int idx = m_invGrid->findById(itemId);
            if (idx >= 0) m_invGrid->setItemTitle(static_cast<size_t>(idx), newName);
            updateInventoryActions();
        } else {
            loadInventory(itemId, false);
        }
    });
}

void WorldsDialog::deleteSelectedItems() {
    auto sel = m_invGrid->selectedIndices();
    if (sel.empty()) return;
    std::string msg = I18n::trn("WorldsDialog", "Delete %n item(s)?", static_cast<int>(sel.size()));
    if (!GtkUtil::questionBox(m_owner, I18n::tr("WorldsDialog", "Delete"), msg,
                              I18n::tr("WorldsDialog", "Delete"), I18n::tr("WorldsDialog", "Cancel"), false)) {
        return;
    }
    std::vector<int> ids;
    for (size_t i : sel) ids.push_back(m_invGrid->item(i).id);
    deleteBatch("/api/inventory/delete", ids, [this]() { loadInventory(0, false); });
}

void WorldsDialog::showItemMenu(int idx, GdkEventButton *event) {
    auto sel = m_invGrid->selectedIndices();
    if (sel.empty() || idx < 0) return;

    GtkWidget *menu = gtk_menu_new();
    if (sel.size() == 1) {
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Export..."), [this]() { exportSelectedItems(); });
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Rename"), [this, sel]() {
            m_invGrid->beginRename(sel[0]);
        });
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Scale..."), [this]() { scaleSelectedItem(); });
        GtkUtil::addMenuSeparator(menu);
        GtkUtil::addMenuItem(menu, I18n::tr("WorldsDialog", "Delete..."), [this]() { deleteSelectedItems(); });
    } else {
        int n = static_cast<int>(sel.size());
        GtkUtil::addMenuItem(menu, I18n::trn("WorldsDialog", "Export %n item(s)...", n),
                             [this]() { exportSelectedItems(); });
        GtkUtil::addMenuItem(menu, I18n::trn("WorldsDialog", "Delete %n item(s)", n),
                             [this]() { deleteSelectedItems(); });
    }
    GtkUtil::popupMenu(menu, event);
}

// =========================================================================
// SHARED HELPERS
// =========================================================================

void WorldsDialog::refreshAfterImport(const std::string &kind, int select) {
    if (kind == "map") loadWorlds(select, false);
    else if (kind == "avatar") loadAvatars(select, false);
    else loadInventory(select, false);
}

std::shared_ptr<ChildProcess> WorldsDialog::launch(const std::string &mode, int world) {
    std::shared_ptr<ChildProcess> client;
    if (mode != "avatar" && world > 0 && onLaunchWorldRequested) {
        std::string worldName;
        int idx = m_worldsGrid ? m_worldsGrid->findById(world) : -1;
        if (idx >= 0) worldName = m_worldsGrid->item(static_cast<size_t>(idx)).title;
        std::string published = Settings::worldPublishedDate(world);
        if (published.empty()) {
            auto pit = m_worldPublished.find(world);
            if (pit != m_worldPublished.end()) published = pit->second;
        }
        client = onLaunchWorldRequested(world, worldName, published, mode);
    } else {
        client = GameLauncher::start(m_path, m_exe, LocalServerUrl, mode, world, m_owner);
    }
    if (client) {
        m_clients.erase(std::remove_if(m_clients.begin(), m_clients.end(),
                                       [](const auto &w) { return w.expired(); }),
                        m_clients.end());
        m_clients.push_back(client);
    }
    return client;
}

void WorldsDialog::exportBatch(const std::string &endpoint,
                               const std::vector<std::pair<int, std::string>> &items,
                               const std::string &ext) {
    if (items.size() == 1) {
        std::string suggested = Util::safeFileName(items[0].second) + ext;
        std::string dest = GtkUtil::saveFileDialog(m_owner, I18n::tr("WorldsDialog", "Export"),
                                                   suggested, "*" + ext, {"*" + ext});
        if (dest.empty()) return;
        HttpRequest req;
        req.url = LocalServerUrl + endpoint + "?id=" + std::to_string(items[0].first);
        req.timeoutMs = 30000;
        HttpResponse res = Http::syncUi(req);
        if (res.ok()) Util::writeFileAtomic(dest, res.body);
        return;
    }

    std::string dir = GtkUtil::selectFolderDialog(m_owner, I18n::tr("WorldsDialog", "Export to folder"));
    if (dir.empty()) return;
    for (const auto &[id, name] : items) {
        HttpRequest req;
        req.url = LocalServerUrl + endpoint + "?id=" + std::to_string(id);
        req.timeoutMs = 30000;
        HttpResponse res = Http::syncUi(req);
        if (res.ok()) {
            std::string useExt = Util::startsWith(res.body, "OKI1") ? ".kgitem" : ext;
            Util::writeFileAtomic(Util::uniqueFilePath(dir, name, useExt), res.body);
        }
    }
}

void WorldsDialog::deleteBatch(const std::string &endpoint, const std::vector<int> &ids,
                               std::function<void()> done) {
    if (ids.empty()) {
        if (done) done();
        return;
    }
    auto remaining = std::make_shared<int>(static_cast<int>(ids.size()));
    std::weak_ptr<bool> weak = m_alive;
    for (int id : ids) {
        HttpRequest req;
        req.method = "POST";
        req.url = LocalServerUrl + endpoint + "?id=" + std::to_string(id);
        req.timeoutMs = ApiTimeoutMs;
        Http::async(std::move(req), [weak, remaining, done](HttpResponse) {
            if (weak.expired()) return;
            if (--(*remaining) == 0 && done) done();
        });
    }
}
