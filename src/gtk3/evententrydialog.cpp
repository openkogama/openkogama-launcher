#include "evententrydialog.h"
#include "account.h"
#include "paths.h"
#include "settings.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/i18n.h"
#include "core/imageutil.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace {

constexpr int64_t MaxMap = 50LL * 1024 * 1024;
constexpr int64_t MaxZip = 100LL * 1024 * 1024;
constexpr int64_t MaxPlugins = 50LL * 1024 * 1024;
constexpr int MaxPictureWidth = 1280;
constexpr int MaxName = 100;
constexpr int MaxShort = 100;
constexpr int MaxPlayers = 20;
constexpr int MaxAbout = 1000;
constexpr int LocalTimeoutMs = 15000;
constexpr int UploadTimeoutMs = 60000;

constexpr int ChooseFile = -1;
constexpr int ChosenFile = -2;
constexpr int ChooseZip = -3;

std::string encodeEntryPicture(std::string_view rawBytes) {
    if (rawBytes.empty()) return {};
    auto pb = ImageUtil::decodeAny(rawBytes);
    if (!pb) return {};
    int w = gdk_pixbuf_get_width(pb.get());
    int h = gdk_pixbuf_get_height(pb.get());
    if (w > MaxPictureWidth && w > 0 && h > 0) {
        int nh = std::max(1, h * MaxPictureWidth / w);
        pb.reset(gdk_pixbuf_scale_simple(pb.get(), MaxPictureWidth, nh, GDK_INTERP_BILINEAR));
    }
    return ImageUtil::encodeJpeg(pb.get(), 90);
}

} // namespace

EventEntryDialog::EventEntryDialog(GtkWindow *parent, const std::string &eventTitle, std::optional<int64_t> endsUtc)
    : m_eventTitle(eventTitle), m_endsUtc(endsUtc) {
    m_dialog = gtk_dialog_new_with_buttons(
        I18n::fmt(I18n::tr("EventEntryDialog", "Send your map to %1"), eventTitle).c_str(),
        parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("EventEntryDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("EventEntryDialog", "Send").c_str(), GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(m_dialog), 520, -1);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_dialog), "/logo.png");
    m_sendBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_ACCEPT);
    GtkUtil::addClass(m_sendBtn, "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_ACCEPT);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(m_dialog));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 10);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_box_pack_start(GTK_BOX(area), grid, TRUE, TRUE, 0);

    int row = 0;

    // Row 0: Map combo
    m_mapCombo = gtk_combo_box_text_new();
    gtk_widget_set_hexpand(m_mapCombo, TRUE);
    m_comboValues = {ChooseFile, ChooseZip};
    m_comboNames = {
        I18n::tr("EventEntryDialog", "Map file..."),
        I18n::tr("EventEntryDialog", "Zip with several worlds or plugins..."),
    };
    for (const auto &n : m_comboNames) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_mapCombo), n.c_str());
    gtk_combo_box_set_active(GTK_COMBO_BOX(m_mapCombo), 0);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Map:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_mapCombo, 1, row, 1, 1);
    ++row;

    // Row 1: Zip hint
    m_zipHint = GtkUtil::makeLabel(
        I18n::tr("EventEntryDialog", "The zip goes as it is, so put all the worlds, plugins, scripts and pictures in it."),
        true);
    GtkUtil::addClass(m_zipHint, "muted");
    gtk_widget_set_no_show_all(m_zipHint, TRUE);
    gtk_grid_attach(GTK_GRID(grid), m_zipHint, 1, row, 1, 1);
    ++row;

    // Row 2: Name
    m_nameEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(m_nameEntry), MaxName);
    gtk_widget_set_hexpand(m_nameEntry, TRUE);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Name:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_nameEntry, 1, row, 1, 1);
    ++row;

    // Row 3: Description
    GtkWidget *aboutSc = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(aboutSc, "bordered");
    gtk_widget_set_size_request(aboutSc, -1, 84);
    m_aboutView = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m_aboutView), GTK_WRAP_WORD_CHAR);
    gtk_container_add(GTK_CONTAINER(aboutSc), m_aboutView);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Description:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), aboutSc, 1, row, 1, 1);
    ++row;

    // Row 4: Team
    m_teamEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(m_teamEntry), MaxShort);
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_teamEntry),
                                   I18n::tr("EventEntryDialog", "OpenKogama names of your teammates, if any").c_str());
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Team:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_teamEntry, 1, row, 1, 1);
    ++row;

    // Row 5: Built on
    m_builtEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(m_builtEntry), MaxShort);
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_builtEntry),
                                   I18n::tr("EventEntryDialog", "For example OpenKogama 2018, Regama or KoGaMap").c_str());
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Built on:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_builtEntry, 1, row, 1, 1);
    ++row;

    // Row 6: Players
    m_playersEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(m_playersEntry), MaxPlayers);
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_playersEntry),
                                   I18n::tr("EventEntryDialog", "For example 1-8").c_str());
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Players:")), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_playersEntry, 1, row, 1, 1);
    ++row;

    // Row 7: Picture
    m_picRowLabel = GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Picture:"));
    m_picRowBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_picBtn = GtkUtil::makeButton(I18n::tr("EventEntryDialog", "Choose..."));
    m_picLabel = GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "None"));
    GtkUtil::addClass(m_picLabel, "muted");
    gtk_box_pack_start(GTK_BOX(m_picRowBox), m_picBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_picRowBox), m_picLabel, TRUE, TRUE, 0);
    gtk_grid_attach(GTK_GRID(grid), m_picRowLabel, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_picRowBox, 1, row, 1, 1);
    ++row;

    // Row 8: Plugins and scripts
    m_plugRowLabel = GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "Plugins and scripts:"));
    m_plugRowBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_plugBtn = GtkUtil::makeButton(I18n::tr("EventEntryDialog", "Choose..."));
    m_plugLabel = GtkUtil::makeLabel(I18n::tr("EventEntryDialog", "None"));
    GtkUtil::addClass(m_plugLabel, "muted");
    gtk_box_pack_start(GTK_BOX(m_plugRowBox), m_plugBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_plugRowBox), m_plugLabel, TRUE, TRUE, 0);
    gtk_grid_attach(GTK_GRID(grid), m_plugRowLabel, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), m_plugRowBox, 1, row, 1, 1);

    GtkWidget *note = GtkUtil::makeLabel(
        I18n::tr("EventEntryDialog",
                 "Sending again replaces your entry until the contest ends. Send only your own work, following the rules and the terms of use."),
        true);
    GtkUtil::addClass(note, "muted");
    gtk_box_pack_start(GTK_BOX(area), note, FALSE, FALSE, 0);

    m_progress = gtk_progress_bar_new();
    gtk_widget_set_no_show_all(m_progress, TRUE);
    gtk_box_pack_start(GTK_BOX(area), m_progress, FALSE, FALSE, 0);

    g_signal_connect(m_mapCombo, "changed", G_CALLBACK(+[](GtkComboBox *c, gpointer d) {
        auto *self = static_cast<EventEntryDialog *>(d);
        if (!self->m_updatingCombo) self->mapChosen(gtk_combo_box_get_active(c));
    }), this);

    g_signal_connect(m_nameEntry, "changed", G_CALLBACK(+[](GtkEditable *e, gpointer d) {
        auto *self = static_cast<EventEntryDialog *>(d);
        if (std::string(gtk_entry_get_text(GTK_ENTRY(e))) != self->m_suggestedName) {
            self->m_suggestedName.clear();
        }
    }), this);

    g_signal_connect(m_picBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<EventEntryDialog *>(d)->choosePicture();
    }), this);
    g_signal_connect(m_plugBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<EventEntryDialog *>(d)->choosePlugins();
    }), this);

    loadWorlds();
}

EventEntryDialog::~EventEntryDialog() {
    m_alive.reset();
    if (m_http) m_http->cancel();
    if (m_dialog) gtk_widget_destroy(m_dialog);
}

int EventEntryDialog::selectedWorldId() const {
    int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_mapCombo));
    if (idx >= 0 && static_cast<size_t>(idx) < m_comboValues.size() && m_comboValues[static_cast<size_t>(idx)] > 0) {
        return m_comboValues[static_cast<size_t>(idx)];
    }
    return 0;
}

bool EventEntryDialog::zipChosen() const {
    return selectedWorldId() == 0 && !m_mapFile.empty() && m_isZip;
}

void EventEntryDialog::loadWorlds() {
    HttpRequest req;
    req.url = LocalServerUrl + "/api/worlds";
    req.timeoutMs = LocalTimeoutMs;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired() || !res.ok()) return;
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!arr.is_array()) return;

        std::vector<std::pair<int, std::string>> worlds;
        for (const auto &w : arr) {
            if (!w.is_object()) continue;
            int id = JsonUtil::get(w, "id", 0);
            std::string name = Util::trim(JsonUtil::get(w, "name", ""));
            if (id > 0 && !name.empty()) worlds.emplace_back(id, name);
        }
        if (worlds.empty()) return;

        m_updatingCombo = true;
        int insertAt = 0;
        for (const auto &[id, name] : worlds) {
            m_comboValues.insert(m_comboValues.begin() + insertAt, id);
            m_comboNames.insert(m_comboNames.begin() + insertAt, name);
            gtk_combo_box_text_insert_text(GTK_COMBO_BOX_TEXT(m_mapCombo), insertAt, name.c_str());
            ++insertAt;
        }
        if (m_mapFile.empty()) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(m_mapCombo), 0);
            m_lastMapIdx = 0;
            m_updatingCombo = false;
            suggestName(worlds.front().second);
            updatePictureLabel();
            updateZipVisibility();
        } else {
            m_lastMapIdx += insertAt;
            m_updatingCombo = false;
        }
    });
}

void EventEntryDialog::suggestName(const std::string &suggestion) {
    std::string cur = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_nameEntry)));
    if (cur.empty() || cur == m_suggestedName) {
        m_suggestedName = Util::utf8Truncate(Util::trim(suggestion), MaxName);
        gtk_entry_set_text(GTK_ENTRY(m_nameEntry), m_suggestedName.c_str());
    }
}

void EventEntryDialog::updatePictureLabel() {
    if (!m_pictureFile.empty()) {
        gtk_label_set_text(GTK_LABEL(m_picLabel), fs::path(m_pictureFile).filename().string().c_str());
    } else if (selectedWorldId() > 0) {
        gtk_label_set_text(GTK_LABEL(m_picLabel), I18n::tr("EventEntryDialog", "The world's picture").c_str());
    } else {
        gtk_label_set_text(GTK_LABEL(m_picLabel), I18n::tr("EventEntryDialog", "None").c_str());
    }
}

void EventEntryDialog::updateZipVisibility() {
    bool isZip = zipChosen();
    gtk_widget_set_visible(m_zipHint, isZip ? TRUE : FALSE);
    gtk_widget_set_visible(m_picRowLabel, isZip ? FALSE : TRUE);
    gtk_widget_set_visible(m_picRowBox, isZip ? FALSE : TRUE);
    gtk_widget_set_visible(m_plugRowLabel, isZip ? FALSE : TRUE);
    gtk_widget_set_visible(m_plugRowBox, isZip ? FALSE : TRUE);
}

void EventEntryDialog::mapChosen(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_comboValues.size()) return;
    int val = m_comboValues[static_cast<size_t>(index)];

    if (val == ChooseFile || val == ChooseZip) {
        auto files = GtkUtil::openFilesDialog(
            GTK_WINDOW(m_dialog),
            val == ChooseZip ? I18n::tr("EventEntryDialog", "Choose your zip")
                             : I18n::tr("EventEntryDialog", "Choose your map"),
            val == ChooseZip ? I18n::tr("EventEntryDialog", "Zip archives (*.zip)")
                             : I18n::tr("EventEntryDialog", "Maps (*.kgmap *.kgm)"),
            val == ChooseZip ? std::vector<std::string>{"*.zip", "*.ZIP"}
                             : std::vector<std::string>{"*.kgmap", "*.kgm"});
        if (files.empty()) {
            m_updatingCombo = true;
            gtk_combo_box_set_active(GTK_COMBO_BOX(m_mapCombo), m_lastMapIdx);
            m_updatingCombo = false;
            return;
        }
        std::string path = files.front();
        m_mapFile = path;
        m_isZip = (val == ChooseZip || Util::endsWithI(path, ".zip"));
        std::string base = fs::path(path).filename().string();

        m_updatingCombo = true;
        int chosenIdx = -1;
        for (size_t i = 0; i < m_comboValues.size(); ++i) {
            if (m_comboValues[i] == ChosenFile) { chosenIdx = static_cast<int>(i); break; }
        }
        if (chosenIdx >= 0) {
            gtk_combo_box_text_remove(GTK_COMBO_BOX_TEXT(m_mapCombo), chosenIdx);
            m_comboValues.erase(m_comboValues.begin() + chosenIdx);
            m_comboNames.erase(m_comboNames.begin() + chosenIdx);
        }
        int insertAt = 0;
        for (size_t i = 0; i < m_comboValues.size(); ++i) {
            if (m_comboValues[i] == ChooseFile) { insertAt = static_cast<int>(i); break; }
        }
        m_comboValues.insert(m_comboValues.begin() + insertAt, ChosenFile);
        m_comboNames.insert(m_comboNames.begin() + insertAt, base);
        gtk_combo_box_text_insert_text(GTK_COMBO_BOX_TEXT(m_mapCombo), insertAt, base.c_str());
        gtk_combo_box_set_active(GTK_COMBO_BOX(m_mapCombo), insertAt);
        m_lastMapIdx = insertAt;
        m_updatingCombo = false;

        suggestName(fs::path(path).stem().string());
    } else if (val > 0) {
        m_lastMapIdx = index;
        suggestName(m_comboNames[static_cast<size_t>(index)]);
    } else {
        m_lastMapIdx = index;
    }

    updatePictureLabel();
    updateZipVisibility();
}

void EventEntryDialog::choosePicture() {
    auto files = GtkUtil::openFilesDialog(
        GTK_WINDOW(m_dialog), I18n::tr("EventEntryDialog", "Choose a picture"),
        "Pictures (*.png *.jpg *.jpeg *.bmp *.webp)",
        {"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.webp"});
    if (files.empty()) return;
    bool ok = false;
    std::string data = Util::readFile(files.front(), &ok);
    if (!ok || !ImageUtil::decodeAny(data)) {
        GtkUtil::warningBox(GTK_WINDOW(m_dialog), m_eventTitle,
                            I18n::tr("EventEntryDialog", "Could not open this picture."));
        return;
    }
    m_pictureFile = files.front();
    updatePictureLabel();
}

void EventEntryDialog::choosePlugins() {
    auto files = GtkUtil::openFilesDialog(
        GTK_WINDOW(m_dialog), I18n::tr("EventEntryDialog", "Choose plugins and scripts"),
        "Zip archives (*.zip)", {"*.zip", "*.ZIP"});
    if (files.empty()) return;
    m_pluginsFile = files.front();
    gtk_label_set_text(GTK_LABEL(m_plugLabel), fs::path(m_pluginsFile).filename().string().c_str());
}

void EventEntryDialog::setBusy(bool busy) {
    m_busy = busy;
    gboolean en = busy ? FALSE : TRUE;
    gtk_widget_set_sensitive(m_mapCombo, en);
    gtk_widget_set_sensitive(m_nameEntry, en);
    gtk_widget_set_sensitive(m_aboutView, en);
    gtk_widget_set_sensitive(m_teamEntry, en);
    gtk_widget_set_sensitive(m_builtEntry, en);
    gtk_widget_set_sensitive(m_playersEntry, en);
    gtk_widget_set_sensitive(m_picBtn, en);
    gtk_widget_set_sensitive(m_plugBtn, en);
    gtk_widget_set_sensitive(m_sendBtn, en);
    gtk_widget_set_visible(m_progress, busy ? TRUE : FALSE);
    if (busy) gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m_progress), 0.0);
}

void EventEntryDialog::fail(const std::string &msg) {
    setBusy(false);
    GtkUtil::warningBox(GTK_WINDOW(m_dialog), m_eventTitle, msg);
}

void EventEntryDialog::startSend() {
    if (m_endsUtc && Util::nowSec() >= *m_endsUtc) {
        fail(I18n::tr("EventEntryDialog", "The contest no longer takes entries."));
        return;
    }
    if (Account::name().empty()) {
        fail(I18n::tr("EventEntryDialog", "Sign in to your OpenKogama account first."));
        return;
    }
    if (Util::trim(gtk_entry_get_text(GTK_ENTRY(m_nameEntry))).empty()) {
        fail(I18n::tr("EventEntryDialog", "Give your map a name."));
        gtk_widget_grab_focus(m_nameEntry);
        return;
    }
    int worldId = selectedWorldId();
    if (worldId == 0 && m_mapFile.empty()) {
        fail(I18n::tr("EventEntryDialog", "Choose one of your worlds or a map file."));
        return;
    }

    setBusy(true);
    std::weak_ptr<bool> weak = m_alive;

    if (worldId > 0) {
        HttpRequest req;
        req.url = LocalServerUrl + "/api/worlds/export?id=" + std::to_string(worldId);
        req.timeoutMs = LocalTimeoutMs;
        req.maxResponseBytes = MaxMap + 1;
        m_http = Http::async(std::move(req), [this, weak, worldId](HttpResponse res) {
            if (weak.expired()) return;
            m_http.reset();
            if (!res.ok() || res.body.empty()) {
                fail(I18n::tr("EventEntryDialog", "Could not export this world."));
                return;
            }
            if (static_cast<int64_t>(res.body.size()) > MaxMap) {
                fail(I18n::tr("EventEntryDialog", "This world is bigger than 50 MB."));
                return;
            }
            std::string mapBytes = std::move(res.body);
            if (!m_pictureFile.empty()) {
                collect(mapBytes, {});
                return;
            }
            HttpRequest tReq;
            tReq.url = LocalServerUrl + "/api/worlds/thumbnail?id=" + std::to_string(worldId);
            tReq.timeoutMs = LocalTimeoutMs;
            m_http = Http::async(std::move(tReq), [this, weak, mapBytes = std::move(mapBytes)](HttpResponse tr) {
                if (weak.expired()) return;
                m_http.reset();
                collect(mapBytes, tr.ok() ? tr.body : std::string{});
            });
        });
        return;
    }

    int64_t limit = m_isZip ? MaxZip : MaxMap;
    int64_t sz = Util::fileSize(m_mapFile);
    bool ok = false;
    std::string mapBytes = (sz > 0 && sz <= limit) ? Util::readFile(m_mapFile, &ok) : std::string{};
    if (!ok || mapBytes.empty() || static_cast<int64_t>(mapBytes.size()) > limit) {
        fail(m_isZip ? I18n::tr("EventEntryDialog", "Could not read this zip, or it is bigger than 100 MB.")
                     : I18n::tr("EventEntryDialog", "Could not read this map, or it is bigger than 50 MB."));
        return;
    }
    if (m_isZip && !Util::startsWith(mapBytes, std::string_view("PK\x03\x04", 4))) {
        fail(I18n::tr("EventEntryDialog", "This file is not a zip archive."));
        return;
    }
    collect(mapBytes, {});
}

void EventEntryDialog::collect(const std::string &mapBytes, const std::string &worldThumbnail) {
    m_parts.clear();
    m_parts.emplace_back("map", mapBytes);

    if (!zipChosen()) {
        std::string rawPic;
        if (!m_pictureFile.empty()) rawPic = Util::readFile(m_pictureFile);
        else rawPic = worldThumbnail;
        std::string picJpg = encodeEntryPicture(rawPic);
        if (!picJpg.empty()) m_parts.emplace_back("picture", std::move(picJpg));

        if (!m_pluginsFile.empty()) {
            int64_t sz = Util::fileSize(m_pluginsFile);
            bool ok = false;
            std::string plug = (sz > 0 && sz <= MaxPlugins) ? Util::readFile(m_pluginsFile, &ok) : std::string{};
            if (!ok || plug.empty() || !Util::startsWith(plug, std::string_view("PK\x03\x04", 4))) {
                fail(I18n::tr("EventEntryDialog", "Plugins and scripts go in one zip file of up to 50 MB."));
                return;
            }
            m_parts.emplace_back("plugins", std::move(plug));
        }
    }

    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(m_aboutView));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    gchar *aboutRaw = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
    std::string about = Util::utf8Truncate(Util::trim(aboutRaw ? aboutRaw : ""), MaxAbout);
    g_free(aboutRaw);

    nlohmann::json info = {
        {"name", Util::trim(gtk_entry_get_text(GTK_ENTRY(m_nameEntry)))},
        {"about", about},
        {"team", Util::trim(gtk_entry_get_text(GTK_ENTRY(m_teamEntry)))},
        {"built", Util::trim(gtk_entry_get_text(GTK_ENTRY(m_builtEntry)))},
        {"players", Util::trim(gtk_entry_get_text(GTK_ENTRY(m_playersEntry)))},
    };
    m_parts.emplace_back("info", info.dump());

    m_totalBytes = 0;
    for (const auto &[_, body] : m_parts) m_totalBytes += static_cast<int64_t>(body.size());
    m_sentBytes = 0;
    uploadNextPart(0);
}

void EventEntryDialog::uploadNextPart(size_t partIdx) {
    if (partIdx >= m_parts.size()) {
        setBusy(false);
        std::string msg = m_endsUtc
                              ? I18n::fmt(I18n::tr("EventEntryDialog",
                                                   "Your map is in. You can send it again until %1 to replace it."),
                                          Util::formatLocalDateTime(*m_endsUtc))
                              : I18n::tr("EventEntryDialog", "Your map is in.");
        GtkUtil::infoBox(GTK_WINDOW(m_dialog), m_eventTitle, msg);
        m_accepted = true;
        gtk_dialog_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_OK);
        return;
    }

    const auto &[partName, body] = m_parts[partIdx];
    HttpRequest req;
    req.method = "POST";
    req.url = Settings::accountsUrl() + "/event/entry?part=" + Util::urlEncode(partName);
    req.headers["Authorization"] = Account::authHeader();
    req.contentType = (partName == "info") ? "application/json" : "application/octet-stream";
    req.body = body;
    req.timeoutMs = UploadTimeoutMs;
    req.followRedirects = false;

    int64_t partSize = static_cast<int64_t>(body.size());
    std::weak_ptr<bool> weak = m_alive;
    m_http = Http::async(std::move(req), [this, weak, partIdx, partSize](HttpResponse res) {
        if (weak.expired()) return;
        m_http.reset();
        if (res.cancelled) return;
        if (res.status == 200) {
            m_sentBytes += partSize;
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m_progress),
                                          std::clamp(static_cast<double>(m_sentBytes) / std::max<int64_t>(1, m_totalBytes), 0.0, 1.0));
            uploadNextPart(partIdx + 1);
            return;
        }
        if (res.status == 401) {
            Account::expired();
            fail(I18n::tr("EventEntryDialog", "Your sign-in has expired. Sign in again and send the map once more."));
            return;
        }
        Account::Reply r;
        r.status = res.status;
        auto parsed = nlohmann::json::parse(res.body, nullptr, false);
        if (parsed.is_object()) r.body = std::move(parsed);
        fail(r.error());
    });
}

bool EventEntryDialog::run() {
    gtk_widget_show_all(m_dialog);
    updateZipVisibility();
    for (;;) {
        gint resp = gtk_dialog_run(GTK_DIALOG(m_dialog));
        if (resp == GTK_RESPONSE_OK && m_accepted) return true;
        if (resp == GTK_RESPONSE_ACCEPT) {
            if (!m_busy) startSend();
            continue;
        }
        if (m_http) m_http->cancel();
        return false;
    }
}
