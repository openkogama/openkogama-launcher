#include "serverdialog.h"
#include "paths.h"
#include "serverconfigdialog.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/i18n.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace {

constexpr int MaxTitle = 40;
constexpr int MaxRules = 10;
constexpr int MaxRule = 100;
constexpr size_t MaxPictureBytes = 256 * 1024;
constexpr int PictureW = 800;
constexpr int PictureH = 320;
constexpr int PreviewW = 200;
constexpr int PreviewH = 80;
constexpr const char *PictureName = "thumbnail.jpg";

} // namespace

ServerDialog::ServerDialog(GtkWindow *parent) {
    m_dialog = gtk_dialog_new_with_buttons(
        I18n::tr("ServerDialog", "Server").c_str(), parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("ServerDialog", "Close").c_str(), GTK_RESPONSE_CLOSE,
        I18n::tr("ServerDialog", "Save").c_str(), GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(m_dialog), 580, 520);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_dialog), "/logo.png");
    m_saveBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_ACCEPT);
    GtkUtil::addClass(m_saveBtn, "primary");

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(m_dialog));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 10);

    m_notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(area), m_notebook, TRUE, TRUE, 0);

    m_adminStatus = GtkUtil::makeLabel("", true);
    GtkUtil::addClass(m_adminStatus, "muted");
    gtk_widget_set_no_show_all(m_adminStatus, TRUE);
    gtk_box_pack_start(GTK_BOX(area), m_adminStatus, FALSE, FALSE, 0);

    m_statusLabel = GtkUtil::makeLabel("", true);
    GtkUtil::addClass(m_statusLabel, "error-text");
    gtk_widget_set_no_show_all(m_statusLabel, TRUE);
    gtk_box_pack_start(GTK_BOX(area), m_statusLabel, FALSE, FALSE, 0);

    // 6 tabs in exact v1.10.4 order: General, Players, Bans, Admins, Plugins, Advanced
    gtk_notebook_append_page(GTK_NOTEBOOK(m_notebook), buildGeneralPage(),
                             gtk_label_new(I18n::tr("ServerDialog", "General").c_str()));

    m_adminTabs = std::make_unique<AdminTabs>(GTK_NOTEBOOK(m_notebook), m_adminStatus, GTK_WINDOW(m_dialog));

    m_pluginsPage = std::make_unique<PluginsPage>();
    gtk_notebook_append_page(GTK_NOTEBOOK(m_notebook), m_pluginsPage->widget(),
                             gtk_label_new(I18n::tr("ServerDialog", "Plugins").c_str()));

    gtk_notebook_append_page(GTK_NOTEBOOK(m_notebook), buildAdvancedPage(),
                             gtk_label_new(I18n::tr("ServerDialog", "Advanced").c_str()));

    g_signal_connect(m_notebook, "switch-page",
                     G_CALLBACK(+[](GtkNotebook *, GtkWidget *, guint page, gpointer d) {
                         static_cast<ServerDialog *>(d)->onTabSwitched(static_cast<int>(page));
                     }), this);

    load();
}

ServerDialog::~ServerDialog() {
    m_adminTabs.reset();
    m_pluginsPage.reset();
    if (m_dialog) gtk_widget_destroy(m_dialog);
}

GtkWidget *ServerDialog::buildGeneralPage() {
    GtkWidget *sc = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sc), GTK_SHADOW_NONE);

    GtkWidget *grid = gtk_grid_new();
    gtk_widget_set_margin_top(grid, 12);
    gtk_widget_set_margin_bottom(grid, 8);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 16);
    gtk_container_add(GTK_CONTAINER(sc), grid);

    int row = 0;

    // Name
    m_titleEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(m_titleEntry), MaxTitle);
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_titleEntry), "OpenKogama");
    gtk_widget_set_hexpand(m_titleEntry, TRUE);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "Name:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_titleEntry, 1, row, 1, 1);
    ++row;

    // Picture
    GtkWidget *picRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *picFrame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_size_request(picFrame, PreviewW, PreviewH);
    GtkUtil::addClass(picFrame, "server-picture");
    m_pictureImg = gtk_image_new();
    gtk_widget_set_no_show_all(m_pictureImg, TRUE);
    m_pictureLbl = GtkUtil::makeLabel(I18n::tr("ServerDialog", "No picture"), false, 0.5f);
    gtk_widget_set_valign(m_pictureLbl, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(picFrame), m_pictureImg, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(picFrame), m_pictureLbl, TRUE, TRUE, 0);

    GtkWidget *picBtns = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *chooseBtn = GtkUtil::makeButton(I18n::tr("ServerDialog", "Choose..."));
    m_removePicBtn = GtkUtil::makeButton(I18n::tr("ServerDialog", "Remove"));
    gtk_box_pack_start(GTK_BOX(picBtns), chooseBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(picBtns), m_removePicBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(picRow), picFrame, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(picRow), picBtns, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "Picture:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), picRow, 1, row, 1, 1);
    ++row;

    g_signal_connect(chooseBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<ServerDialog *>(d)->choosePicture();
    }), this);
    g_signal_connect(m_removePicBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<ServerDialog *>(d)->removePicture();
    }), this);

    // Public list
    m_publicCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Show it to everyone under Public on the Servers tab").c_str());
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "Public list:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_publicCheck, 1, row, 1, 1);
    ++row;

    // Who can join
    m_accountsCombo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_accountsCombo),
                                   I18n::tr("ServerDialog", "Everyone, accounts keep their name").c_str());
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_accountsCombo),
                                   I18n::tr("ServerDialog", "Only players with an OpenKogama account").c_str());
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_accountsCombo),
                                   I18n::tr("ServerDialog", "Everyone, without accounts").c_str());
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "Who can join:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_accountsCombo, 1, row, 1, 1);
    ++row;

    // Players start in
    m_joinModeCombo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_joinModeCombo), I18n::tr("ServerDialog", "Play mode").c_str());
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_joinModeCombo),
                                   I18n::tr("ServerDialog", "Build mode, everyone builds together").c_str());
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "Players start in:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_joinModeCombo, 1, row, 1, 1);
    ++row;

    // World
    m_keepCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Keep what players change in play mode").c_str());
    m_mixedCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Let all game versions play in one world").c_str());
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "World:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_keepCheck, 1, row, 1, 1);
    ++row;
    gtk_grid_attach(GTK_GRID(grid), m_mixedCheck, 1, row, 1, 1);
    ++row;

    // Rules
    GtkWidget *rulesSc = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(rulesSc, "bordered");
    gtk_widget_set_size_request(rulesSc, -1, 96);
    m_rulesView = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m_rulesView), GTK_WRAP_WORD_CHAR);
    gtk_container_add(GTK_CONTAINER(rulesSc), m_rulesView);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "Rules:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), rulesSc, 1, row, 1, 1);
    ++row;

    GtkWidget *hint = GtkUtil::makeLabel(I18n::tr("ServerDialog", "Saving restarts the server on this computer."), true);
    GtkUtil::addClass(hint, "muted");
    gtk_grid_attach(GTK_GRID(grid), hint, 1, row, 1, 1);

    return sc;
}

GtkWidget *ServerDialog::buildAdvancedPage() {
    GtkWidget *grid = gtk_grid_new();
    gtk_widget_set_margin_top(grid, 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 16);

    int row = 0;

    m_acCrashCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Remove text that crashes the game").c_str());
    m_acSpamCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Limit chat, building and vehicle spam").c_str());
    m_acSpoofCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Stop players from writing as someone else").c_str());
    m_acBuildCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Allow editor actions only in build mode").c_str());

    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServerDialog", "Protection:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_acCrashCheck, 1, row++, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_acSpamCheck, 1, row++, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_acSpoofCheck, 1, row++, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_acBuildCheck, 1, row++, 1, 1);

    m_pSettingsCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Mouse and graphics settings").c_str());
    m_pAvatarsCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "The avatar they use").c_str());
    m_pInventoryCheck = gtk_check_button_new_with_label(
        I18n::tr("ServerDialog", "Models from their inventory").c_str());

    gtk_widget_set_margin_top(m_pSettingsCheck, 10);
    GtkWidget *fromLbl = GtkUtil::makeLabel(I18n::tr("ServerDialog", "From each player's launcher:"));
    gtk_widget_set_margin_top(fromLbl, 10);
    gtk_grid_attach(GTK_GRID(grid), fromLbl, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_pSettingsCheck, 1, row++, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_pAvatarsCheck, 1, row++, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_pInventoryCheck, 1, row++, 1, 1);

    GtkWidget *fileLbl = GtkUtil::makeLabel(I18n::tr("ServerDialog", "File:"));
    gtk_widget_set_margin_top(fileLbl, 10);
    GtkWidget *fileRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(fileRow, 10);
    GtkWidget *editJsonBtn = GtkUtil::makeButton(I18n::tr("ServerDialog", "Edit server.json..."));
    GtkWidget *openDirBtn = GtkUtil::makeButton(I18n::tr("ServerDialog", "Open folder"));
    gtk_box_pack_start(GTK_BOX(fileRow), editJsonBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fileRow), openDirBtn, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), fileLbl, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), fileRow, 1, row, 1, 1);

    g_signal_connect(editJsonBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<ServerDialog *>(d);
        ServerConfigDialog dlg(GTK_WINDOW(self->m_dialog));
        if (dlg.run()) {
            self->m_fileEdited = true;
            self->load();
            if (self->m_adminTabs) self->m_adminTabs->loadAdmins();
        }
    }), this);

    g_signal_connect(openDirBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) {
        Util::openInFileManager(Paths::serverData());
    }), nullptr);

    return grid;
}

void ServerDialog::load() {
    auto cfg = ServerConfigDialog::current();
    gtk_entry_set_text(GTK_ENTRY(m_titleEntry), JsonUtil::get(cfg, "title", "").c_str());

    m_newPicture.reset();
    m_dropPicture = false;
    m_existingPicPath.clear();
    std::string thumb = JsonUtil::get(cfg, "thumbnail", "");
    if (!thumb.empty()) {
        std::string full = (thumb[0] == '/') ? thumb : (Paths::serverData() + "/" + thumb);
        if (Util::fileExists(full)) m_existingPicPath = full;
    }
    updatePicturePreview();

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_publicCheck), JsonUtil::get(cfg, "public", false) ? TRUE : FALSE);

    std::string acc = Util::toLower(JsonUtil::get(cfg, "accounts", "optional"));
    int accIdx = (acc == "online") ? 1 : (acc == "offline" ? 2 : 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(m_accountsCombo), accIdx);

    std::string jm = Util::toLower(JsonUtil::get(cfg, "joinMode", "play"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(m_joinModeCombo), jm == "build" ? 1 : 0);

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_keepCheck), JsonUtil::get(cfg, "keepPlayChanges", false) ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_mixedCheck), JsonUtil::get(cfg, "mixedClients", false) ? TRUE : FALSE);

    std::vector<std::string> rules;
    if (cfg.contains("rules") && cfg["rules"].is_array()) {
        for (const auto &r : cfg["rules"]) {
            if (r.is_string()) rules.push_back(r.get<std::string>());
        }
    }
    std::string rulesText = Util::join(rules, "\n");
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(m_rulesView)),
                             rulesText.c_str(), static_cast<gint>(rulesText.size()));

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_acCrashCheck), JsonUtil::get(cfg, "antiCheatCrash", true) ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_acSpamCheck), JsonUtil::get(cfg, "antiCheatSpam", true) ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_acSpoofCheck), JsonUtil::get(cfg, "antiCheatSpoof", true) ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_acBuildCheck), JsonUtil::get(cfg, "antiCheatBuild", true) ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_pSettingsCheck), JsonUtil::get(cfg, "playerSettings", true) ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_pAvatarsCheck), JsonUtil::get(cfg, "playerAvatars", true) ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_pInventoryCheck), JsonUtil::get(cfg, "playerInventory", true) ? TRUE : FALSE);
}

void ServerDialog::updatePicturePreview() {
    PixbufPtr src;
    if (m_newPicture) {
        src = refPixbuf(m_newPicture.get());
    } else if (!m_dropPicture && !m_existingPicPath.empty()) {
        bool ok = false;
        std::string raw = Util::readFile(m_existingPicPath, &ok);
        if (ok) src = ImageUtil::decodeAny(raw);
    }

    if (src) {
        auto preview = ImageUtil::coverScale(src.get(), PreviewW, PreviewH);
        gtk_image_set_from_pixbuf(GTK_IMAGE(m_pictureImg), preview.get());
        gtk_widget_show(m_pictureImg);
        gtk_widget_hide(m_pictureLbl);
        gtk_widget_set_sensitive(m_removePicBtn, TRUE);
    } else {
        gtk_widget_hide(m_pictureImg);
        gtk_widget_show(m_pictureLbl);
        gtk_widget_set_sensitive(m_removePicBtn, FALSE);
    }
}

void ServerDialog::choosePicture() {
    setStatus({});
    auto files = GtkUtil::openFilesDialog(
        GTK_WINDOW(m_dialog), I18n::tr("ServerDialog", "Server picture"),
        "Images (*.png *.jpg *.jpeg *.webp *.bmp)",
        {"*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp"});
    if (files.empty()) return;
    bool ok = false;
    std::string raw = Util::readFile(files.front(), &ok);
    auto pb = ok ? ImageUtil::decodeAny(raw) : nullptr;
    if (!pb) {
        setStatus(I18n::tr("ServerDialog", "Could not open this picture."));
        return;
    }
    int w = gdk_pixbuf_get_width(pb.get());
    int h = gdk_pixbuf_get_height(pb.get());
    if (w > PictureW || h > PictureH) {
        double sc = std::min(static_cast<double>(PictureW) / w, static_cast<double>(PictureH) / h);
        pb.reset(gdk_pixbuf_scale_simple(pb.get(), std::max(1, static_cast<int>(w * sc)),
                                         std::max(1, static_cast<int>(h * sc)), GDK_INTERP_BILINEAR));
    }
    m_newPicture = std::move(pb);
    m_dropPicture = false;
    updatePicturePreview();
}

void ServerDialog::removePicture() {
    m_newPicture.reset();
    m_dropPicture = true;
    updatePicturePreview();
}

void ServerDialog::setStatus(const std::string &msg) {
    if (msg.empty()) {
        gtk_widget_hide(m_statusLabel);
    } else {
        gtk_label_set_text(GTK_LABEL(m_statusLabel), msg.c_str());
        gtk_widget_show(m_statusLabel);
    }
}

void ServerDialog::onTabSwitched(int pageIndex) {
    int total = gtk_notebook_get_n_pages(GTK_NOTEBOOK(m_notebook));
    bool isSettings = (pageIndex == 0 || pageIndex == total - 1);
    bool isPlugins = (pageIndex == 4);
    gtk_widget_set_visible(m_saveBtn, isSettings ? TRUE : FALSE);
    if (isSettings || isPlugins) {
        gtk_widget_hide(m_adminStatus);
    }
    if (isPlugins && m_pluginsPage) {
        m_pluginsPage->onShown();
    }
    if (m_adminTabs) {
        m_adminTabs->onTabSwitched(pageIndex);
    }
}

bool ServerDialog::save() {
    setStatus({});
    auto before = ServerConfigDialog::current();
    auto cfg = before;

    auto put = [&](const char *key, const nlohmann::json &val, const nlohmann::json &fallback) {
        if (val != fallback || cfg.contains(key)) cfg[key] = val;
    };

    std::string title = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_titleEntry)));
    if (title.empty()) cfg.erase("title");
    else cfg["title"] = title;

    bool pictureChanged = false;
    if (m_newPicture) {
        std::string jpg;
        for (int q : {85, 75, 65, 55, 45}) {
            jpg = ImageUtil::encodeJpeg(m_newPicture.get(), q);
            if (!jpg.empty() && jpg.size() <= MaxPictureBytes) break;
        }
        if (jpg.empty() || jpg.size() > MaxPictureBytes ||
            !Util::writeFileAtomic(Paths::serverData() + "/" + PictureName, jpg)) {
            setStatus(I18n::tr("ServerDialog", "Could not save the picture."));
            return false;
        }
        cfg["thumbnail"] = PictureName;
        pictureChanged = true;
    } else if (m_dropPicture) {
        if (cfg.contains("thumbnail")) pictureChanged = true;
        cfg.erase("thumbnail");
    }

    put("public", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_publicCheck)) != FALSE, false);
    int accIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_accountsCombo));
    put("accounts", accIdx == 1 ? "online" : (accIdx == 2 ? "offline" : "optional"), "optional");
    int jmIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_joinModeCombo));
    put("joinMode", jmIdx == 1 ? "build" : "play", "play");
    put("keepPlayChanges", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_keepCheck)) != FALSE, false);
    put("mixedClients", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_mixedCheck)) != FALSE, false);

    GtkTextBuffer *rbuf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(m_rulesView));
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(rbuf, &s, &e);
    gchar *rulesRaw = gtk_text_buffer_get_text(rbuf, &s, &e, FALSE);
    nlohmann::json rulesArr = nlohmann::json::array();
    if (rulesRaw) {
        for (const auto &line : Util::split(rulesRaw, '\n', true)) {
            std::string t = Util::utf8Truncate(Util::trim(line), MaxRule);
            if (!t.empty()) {
                rulesArr.push_back(t);
                if (static_cast<int>(rulesArr.size()) >= MaxRules) break;
            }
        }
        g_free(rulesRaw);
    }
    if (rulesArr.empty()) cfg.erase("rules");
    else cfg["rules"] = rulesArr;

    put("antiCheatCrash", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_acCrashCheck)) != FALSE, true);
    put("antiCheatSpam", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_acSpamCheck)) != FALSE, true);
    put("antiCheatSpoof", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_acSpoofCheck)) != FALSE, true);
    put("antiCheatBuild", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_acBuildCheck)) != FALSE, true);
    put("playerSettings", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_pSettingsCheck)) != FALSE, true);
    put("playerAvatars", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_pAvatarsCheck)) != FALSE, true);
    put("playerInventory", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_pInventoryCheck)) != FALSE, true);

    if (cfg == before && !pictureChanged) {
        return m_fileEdited;
    }

    if (!Util::writeFileAtomic(ServerConfigDialog::filePath(), cfg.dump(2) + "\n")) {
        setStatus(I18n::fmt(I18n::tr("ServerDialog", "Could not save %1"), ServerConfigDialog::filePath()));
        return false;
    }
    return true;
}

bool ServerDialog::run() {
    gtk_widget_show_all(m_dialog);
    onTabSwitched(0);
    for (;;) {
        gint resp = gtk_dialog_run(GTK_DIALOG(m_dialog));
        if (resp == GTK_RESPONSE_ACCEPT) {
            if (save()) return true;
            if (!gtk_widget_get_visible(m_statusLabel)) return m_fileEdited;
            continue;
        }
        return m_fileEdited;
    }
}
