#include "archivebrowser.h"
#include "paths.h"
#include "theme.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/i18n.h"
#include "core/util.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <regex>

namespace fs = std::filesystem;

namespace {

constexpr size_t PageSize = 60;
constexpr int MaxConcurrentThumbnails = 6;
constexpr size_t MaxCachedThumbnails = 500;
constexpr unsigned int SearchDebounceMs = 150;
constexpr int NetworkTimeoutMs = 30000;
constexpr int ThumbnailTimeoutMs = 10000;
constexpr int ModelSearchChunks = 3;

std::string hex3(int n) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%03x", n);
    return buf;
}

std::string resolveRelativeUrl(const std::string &base, const std::string &rel) {
    if (Util::startsWithI(rel, "https://") || Util::startsWithI(rel, "http://")) return rel;
    std::string b = base;
    while (!b.empty() && b.back() == '/') b.pop_back();
    std::string r = rel;
    while (Util::startsWith(r, "../")) {
        r.erase(0, 3);
        auto slash = b.rfind('/');
        if (slash != std::string::npos && slash > 8) b.resize(slash);
    }
    if (Util::startsWith(r, "/")) {
        Util::Url u = Util::Url::parse(base);
        return u.toString(false) + r;
    }
    return b + "/" + r;
}

std::string capitalizeFirst(const std::string &s) {
    if (s.empty()) return s;
    std::string out = s;
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

uint16_t readLeU16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (uint16_t(p[1]) << 8)); }
uint32_t readLeU32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
float readLeF32(const uint8_t *p) {
    uint32_t u = readLeU32(p);
    float f = 0;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

std::string bytesToHex(const uint8_t *p, size_t len) {
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(hex[p[i] >> 4]);
        out.push_back(hex[p[i] & 0x0F]);
    }
    return out;
}

std::string formatScale(double sc) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4f", sc);
    std::string s(buf);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string itemCategoryPlural(int id) {
    switch (id) {
    case 1: return I18n::tr("ArchiveBrowser", "Custom guns");
    case 2: return I18n::tr("ArchiveBrowser", "Melee weapons");
    case 3: return I18n::tr("ArchiveBrowser", "Costumes");
    case 4: return I18n::tr("ArchiveBrowser", "Doors");
    case 5: return I18n::tr("ArchiveBrowser", "Hovercrafts");
    case 6: return I18n::tr("ArchiveBrowser", "Jetpacks");
    case 7: return I18n::tr("ArchiveBrowser", "Fuel");
    default: return {};
    }
}

std::string itemCategorySingular(uint8_t id) {
    switch (id) {
    case 1: return I18n::tr("ArchiveBrowser", "Custom gun");
    case 2: return I18n::tr("ArchiveBrowser", "Melee weapon");
    case 3: return I18n::tr("ArchiveBrowser", "Costume");
    case 4: return I18n::tr("ArchiveBrowser", "Door");
    case 5: return I18n::tr("ArchiveBrowser", "Hovercraft");
    case 6: return I18n::tr("ArchiveBrowser", "Jetpack");
    case 7: return I18n::tr("ArchiveBrowser", "Fuel");
    default: return {};
    }
}

} // namespace

ArchiveBrowser::ArchiveBrowser(Kind kind) : m_kind(kind) {
    if (kind == Maps) {
        m_archiveUrl = "https://cdn.openkogama.org/maps/v1/";
        m_cardRecordSize = 0;
    } else if (kind == Avatars) {
        m_archiveUrl = "https://cdn.openkogama.org/avatars/v1/";
        m_metaUrl = "https://openkogama.org/avatars/meta.json";
        m_cardRecordSize = 54;
    } else if (kind == Models) {
        m_archiveUrl = "https://cdn.openkogama.org/models/v2/";
        m_metaUrl = "https://openkogama.org/models/meta.json";
        m_cardRecordSize = 57;
    } else {
        m_archiveUrl = "https://cdn.openkogama.org/items/v1/";
        m_cardRecordSize = 54;
    }

    m_root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

    // Toolbar
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_searchEntry = gtk_search_entry_new();
    std::string ph = (kind == Maps) ? I18n::tr("ArchiveBrowser", "Search archived maps...")
                                    : (kind == Avatars) ? I18n::tr("ArchiveBrowser", "Search archived avatars...")
                                                        : (kind == Models) ? I18n::tr("ArchiveBrowser", "Search archived models...")
                                                                           : I18n::tr("ArchiveBrowser", "Search archived items...");
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_searchEntry), ph.c_str());
    gtk_box_pack_start(GTK_BOX(toolbar), m_searchEntry, TRUE, TRUE, 0);

    m_filterCombo = gtk_combo_box_text_new();
    if (kind == Maps) {
        m_filterValues = {"", "www", "br", "friends"};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), I18n::tr("ArchiveBrowser", "All regions").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), "www");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), "br");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), "friends");
    } else if (kind == Items) {
        m_filterValues = {""};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), I18n::tr("ArchiveBrowser", "All categories").c_str());
        for (int c = 1; c <= 7; ++c) {
            m_filterValues.push_back(std::to_string(c));
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), itemCategoryPlural(c).c_str());
        }
    } else {
        m_filterValues = {""};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), I18n::tr("ArchiveBrowser", "All types").c_str());
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(m_filterCombo), 0);
    gtk_box_pack_start(GTK_BOX(toolbar), m_filterCombo, FALSE, FALSE, 0);

    if (kind == Maps) {
        m_yearCombo = gtk_combo_box_text_new();
        m_yearValues = {""};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_yearCombo), I18n::tr("ArchiveBrowser", "All years").c_str());
        gtk_combo_box_set_active(GTK_COMBO_BOX(m_yearCombo), 0);
        gtk_box_pack_start(GTK_BOX(toolbar), m_yearCombo, FALSE, FALSE, 0);
    }

    m_sortCombo = gtk_combo_box_text_new();
    if (kind == Maps) {
        m_sortValues = {"plays", "likes", "new", "name"};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_sortCombo), I18n::tr("ArchiveBrowser", "Most played").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_sortCombo), I18n::tr("ArchiveBrowser", "Most liked").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_sortCombo), I18n::tr("ArchiveBrowser", "Newest").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_sortCombo), I18n::tr("ArchiveBrowser", "Name").c_str());
    } else {
        m_sortValues = {"popular", "name", "cubes"};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_sortCombo), I18n::tr("ArchiveBrowser", "Most popular").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_sortCombo), I18n::tr("ArchiveBrowser", "Name").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_sortCombo), I18n::tr("ArchiveBrowser", "Most cubes").c_str());
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(m_sortCombo), 0);
    gtk_box_pack_start(GTK_BOX(toolbar), m_sortCombo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_root), toolbar, FALSE, FALSE, 0);

    m_statusLabel = GtkUtil::makeLabel("", true);
    GtkUtil::addClass(m_statusLabel, "muted");
    gtk_widget_set_no_show_all(m_statusLabel, TRUE);
    gtk_box_pack_start(GTK_BOX(m_root), m_statusLabel, FALSE, FALSE, 0);

    int tw = (kind == Maps) ? TileGrid::WideTileW : TileGrid::SquareTileW;
    int th = (kind == Maps) ? TileGrid::WideTileH : TileGrid::SquareTileH;
    m_grid = std::make_unique<TileGrid>(tw, th, true);
    gtk_box_pack_start(GTK_BOX(m_root), m_grid->widget(), TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(m_root), GtkUtil::makeSeparator(), FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_selectedLabel = GtkUtil::makeLabel("");
    m_detailLabel = GtkUtil::makeLabel("");
    GtkUtil::addClass(m_detailLabel, "muted");
    m_addBtn = GtkUtil::makeButton("", true, 140);
    gtk_widget_set_sensitive(m_addBtn, FALSE);

    gtk_box_pack_start(GTK_BOX(actions), m_selectedLabel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), m_detailLabel, FALSE, FALSE, 6);
    gtk_box_pack_end(GTK_BOX(actions), m_addBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_root), actions, FALSE, FALSE, 0);

    g_signal_connect(m_searchEntry, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer d) {
        auto *self = static_cast<ArchiveBrowser *>(d);
        Util::cancelTimer(self->m_searchTimer);
        std::weak_ptr<bool> weak = self->m_alive;
        self->m_searchTimer = Util::postAfterMs(SearchDebounceMs, [self, weak]() {
            if (weak.expired()) return;
            self->m_searchTimer = 0;
            if (self->m_kind == Models && !Util::trim(gtk_entry_get_text(GTK_ENTRY(self->m_searchEntry))).empty() &&
                self->m_loadedCardChunks < ModelSearchChunks && !self->m_loadingChunk) {
                self->loadCardChunk(self->m_loadedCardChunks);
            }
            self->applyFilter();
        });
    }), this);

    auto onComboChanged = G_CALLBACK(+[](GtkComboBox *, gpointer d) {
        auto *self = static_cast<ArchiveBrowser *>(d);
        if (!self->m_populatingCombos) self->applyFilter();
    });
    g_signal_connect(m_filterCombo, "changed", onComboChanged, this);
    if (m_yearCombo) g_signal_connect(m_yearCombo, "changed", onComboChanged, this);
    g_signal_connect(m_sortCombo, "changed", onComboChanged, this);

    g_signal_connect(m_addBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<ArchiveBrowser *>(d)->clickAdd();
    }), this);

    m_grid->onSelectionChanged = [this]() { updateSelection(); };
    m_grid->onItemActivated = [this](size_t) { clickAdd(); };
    m_grid->onContextMenu = [this](int idx, GdkEventButton *ev) { showContextMenu(idx, ev); };
    m_grid->onRefreshPressed = [this]() { reload(); };
    m_grid->onNearBottom = [this]() {
        if (m_shownCount < m_filtered.size()) {
            appendPage();
        } else if (m_kind != Maps && !m_loadingChunk && m_loadedCardChunks * m_cardsPerFile < m_totalCards) {
            loadCardChunk(m_loadedCardChunks);
        }
    };

    m_themeListenerId = Theme::addChangedListener([this]() {
        m_placeholder.reset();
        applyFilter();
    });

    updateSelection();
}

ArchiveBrowser::~ArchiveBrowser() {
    m_alive.reset();
    Util::cancelTimer(m_searchTimer);
    if (m_themeListenerId) Theme::removeChangedListener(m_themeListenerId);
    auto disc = [this](GtkWidget *w) {
        if (w && GTK_IS_WIDGET(w)) g_signal_handlers_disconnect_by_data(w, this);
    };
    disc(m_searchEntry);
    disc(m_filterCombo);
    disc(m_yearCombo);
    disc(m_sortCombo);
    disc(m_addBtn);
}

GtkWindow *ArchiveBrowser::parentWindow() const {
    GtkWidget *top = m_root ? gtk_widget_get_toplevel(m_root) : nullptr;
    return (top && GTK_IS_WINDOW(top)) ? GTK_WINDOW(top) : nullptr;
}

void ArchiveBrowser::setEndpoints(const std::string &archiveUrl, const std::string &metaUrl) {
    m_archiveUrl = archiveUrl;
    if (!m_archiveUrl.empty() && m_archiveUrl.back() != '/') m_archiveUrl.push_back('/');
    m_metaUrl = metaUrl;
}

void ArchiveBrowser::ensureLoaded() {
    if (m_loaded || m_loading) return;
    reload();
}

void ArchiveBrowser::reload() {
    ++m_generation;
    m_loaded = false;
    m_loading = true;
    m_importing = false;
    m_entries.clear();
    m_filtered.clear();
    m_shownCount = 0;
    m_loadedCardChunks = 0;
    m_loadingChunk = false;
    m_mapDetails.clear();
    m_mapTitles.clear();
    m_metaRows = nlohmann::json::object();
    m_thumbQueue.clear();
    m_grid->clear();
    setStatus(I18n::tr("ArchiveBrowser", "Loading archive..."));
    updateSelection();
    fetchLatest();
}

std::string ArchiveBrowser::cacheDir() const {
    return Paths::data() + "/cache/archive";
}

std::string ArchiveBrowser::kindPrefix() const {
    if (m_kind == Maps) return "maps";
    if (m_kind == Avatars) return "avatars";
    if (m_kind == Items) return "items";
    return "models";
}

void ArchiveBrowser::pruneCache() const {
    std::string dir = cacheDir();
    std::string basePrefix = kindPrefix() + "-";
    std::string keepPrefix = basePrefix + m_build + "-";
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().string();
        if (Util::startsWith(name, basePrefix) && !Util::startsWith(name, keepPrefix)) {
            fs::remove(entry.path(), ec);
        }
    }
}

void ArchiveBrowser::setStatus(const std::string &text) {
    if (text.empty()) {
        gtk_widget_hide(m_statusLabel);
    } else {
        gtk_label_set_text(GTK_LABEL(m_statusLabel), text.c_str());
        gtk_widget_show(m_statusLabel);
    }
}

void ArchiveBrowser::fetchLatest() {
    HttpRequest req;
    req.url = m_archiveUrl + "latest.json";
    req.timeoutMs = NetworkTimeoutMs;
    req.followRedirects = true;

    int gen = m_generation;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, gen](HttpResponse res) {
        if (weak.expired() || gen != m_generation) return;
        if (!res.ok()) {
            m_loading = false;
            setStatus(I18n::tr("ArchiveBrowser", "Could not load the archive. Check your internet connection."));
            return;
        }
        auto j = nlohmann::json::parse(res.body, nullptr, false);
        std::string build = j.is_object() ? JsonUtil::get(j, "build", "") : "";
        static const std::regex buildRe("^[A-Za-z0-9_-][A-Za-z0-9._-]{0,63}$");
        if (!std::regex_match(build, buildRe)) {
            m_loading = false;
            setStatus(I18n::tr("ArchiveBrowser", "Invalid archive metadata."));
            return;
        }
        m_build = build;
        m_buildUrl = m_archiveUrl + "builds/" + m_build + "/";
        pruneCache();

        if (m_kind == Maps) {
            m_indexPath = (j.contains("index") && j["index"].is_object()) ? JsonUtil::get(j["index"], "path", "index.json") : "index.json";
            std::string imgRel = (j.contains("images") && j["images"].is_object()) ? JsonUtil::get(j["images"], "path", "../../images/") : "../../images/";
            m_imagesUrl = resolveRelativeUrl(m_buildUrl, imgRel);
            if (!m_imagesUrl.empty() && m_imagesUrl.back() != '/') m_imagesUrl.push_back('/');
            m_detailsPath = (j.contains("details") && j["details"].is_object()) ? JsonUtil::get(j["details"], "path", "details/") : "details/";
            m_detailsPerFile = (j.contains("details") && j["details"].is_object()) ? std::max(1, JsonUtil::get(j["details"], "perFile", 1024)) : 1024;
            loadMapArchive();
        } else {
            m_cardsPath = (j.contains("cards") && j["cards"].is_object()) ? JsonUtil::get(j["cards"], "path", "cards/") : "cards/";
            int minRec = (m_kind == Models) ? 57 : 54;
            m_cardRecordSize = (j.contains("cards") && j["cards"].is_object())
                                   ? std::clamp(JsonUtil::get(j["cards"], "record", minRec), minRec, 4096)
                                   : minRec;
            m_cardsPerFile = (j.contains("cards") && j["cards"].is_object())
                                 ? std::clamp(JsonUtil::get(j["cards"], "perFile", 16384), 1, 1 << 20)
                                 : 16384;
            const char *countKey = (m_kind == Avatars) ? "avatars" : (m_kind == Items ? "items" : "models");
            m_totalCards = std::clamp(JsonUtil::get(j, countKey, 0), 0, 1 << 24);
            m_titlesPath = JsonUtil::get(j, "titles", "maps.json");
            m_imagePath = JsonUtil::get(j, "imagePath", "images/");
            loadCardArchive();
        }
    });
}

void ArchiveBrowser::loadMapArchive() {
    std::string cacheFile = cacheDir() + "/maps-" + m_build + "-index.json";
    bool ok = false;
    std::string cached = Util::readFile(cacheFile, &ok);
    if (ok && !cached.empty()) {
        parseMapIndex(cached);
        return;
    }

    HttpRequest req;
    req.url = resolveRelativeUrl(m_buildUrl, m_indexPath);
    req.timeoutMs = NetworkTimeoutMs;
    req.followRedirects = true;

    int gen = m_generation;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, gen, cacheFile](HttpResponse res) {
        if (weak.expired() || gen != m_generation) return;
        if (!res.ok()) {
            m_loading = false;
            setStatus(I18n::tr("ArchiveBrowser", "Could not load archived maps."));
            return;
        }
        Util::writeFileAtomic(cacheFile, res.body);
        parseMapIndex(res.body);
    });
}

void ArchiveBrowser::parseMapIndex(const std::string &jsonBytes) {
    auto doc = nlohmann::json::parse(jsonBytes, nullptr, false);
    if (!doc.is_object() || !doc.contains("fields") || !doc.contains("rows") ||
        !doc["fields"].is_array() || !doc["rows"].is_array()) {
        m_loading = false;
        setStatus(I18n::tr("ArchiveBrowser", "Could not parse archived maps."));
        return;
    }

    std::unordered_map<std::string, int> col;
    for (size_t i = 0; i < doc["fields"].size(); ++i) {
        if (doc["fields"][i].is_string()) col[doc["fields"][i].get<std::string>()] = static_cast<int>(i);
    }
    auto getStr = [&](const nlohmann::json &row, const char *f) -> std::string {
        auto it = col.find(f);
        if (it == col.end() || static_cast<size_t>(it->second) >= row.size()) return {};
        const auto &v = row[static_cast<size_t>(it->second)];
        if (v.is_string()) return v.get<std::string>();
        if (v.is_number_integer()) return std::to_string(v.get<int64_t>());
        return {};
    };
    auto getInt = [&](const nlohmann::json &row, const char *f) -> int64_t {
        auto it = col.find(f);
        if (it == col.end() || static_cast<size_t>(it->second) >= row.size()) return 0;
        const auto &v = row[static_cast<size_t>(it->second)];
        return v.is_number() ? v.get<int64_t>() : 0;
    };

    std::set<std::string> years;
    m_entries.clear();
    const auto &rows = doc["rows"];
    m_entries.reserve(rows.size());

    for (size_t pos = 0; pos < rows.size(); ++pos) {
        const auto &row = rows[pos];
        if (!row.is_array()) continue;
        Entry e;
        e.position = static_cast<int>(pos);
        e.id = static_cast<int>(getInt(row, "id"));
        e.site = getStr(row, "site");
        e.name = Util::trim(getStr(row, "name"));
        if (e.name.empty()) e.name = I18n::tr("ArchiveBrowser", "Untitled map");
        e.author = getStr(row, "author");
        e.plays = getInt(row, "plays");
        e.likes = getInt(row, "likes");
        e.published = getStr(row, "published");
        e.format = getStr(row, "format");
        e.size = getInt(row, "size");
        e.image = getStr(row, "image");
        e.searchText = Util::toLower(e.name + " " + e.author + " " + std::to_string(e.id));

        if (e.published.size() >= 4) {
            std::string yr = e.published.substr(0, 4);
            int yNum = std::atoi(yr.c_str());
            if (yNum >= 2011 && yNum <= 2100) years.insert(yr);
        }
        m_entries.push_back(std::move(e));
    }

    if (m_yearCombo) {
        m_populatingCombos = true;
        gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(m_yearCombo));
        m_yearValues = {""};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_yearCombo), I18n::tr("ArchiveBrowser", "All years").c_str());
        for (auto it = years.rbegin(); it != years.rend(); ++it) {
            m_yearValues.push_back(*it);
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_yearCombo), it->c_str());
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(m_yearCombo), 0);
        m_populatingCombos = false;
    }

    m_loading = false;
    m_loaded = true;
    applyFilter();
}

void ArchiveBrowser::loadCardArchive() {
    m_pendingInitialCardFetches = 1 + (m_titlesPath.empty() ? 0 : 1) + (m_metaUrl.empty() ? 0 : 1);
    m_initialChunk0.clear();

    int gen = m_generation;
    std::weak_ptr<bool> weak = m_alive;

    auto stepDone = [this, weak, gen]() {
        if (weak.expired() || gen != m_generation) return;
        if (--m_pendingInitialCardFetches == 0) finishCardInitialLoad();
    };

    // 1. Chunk 0
    std::string c0File = cacheDir() + "/" + kindPrefix() + "-" + m_build + "-cards-000.bin";
    bool ok0 = false;
    std::string cached0 = Util::readFile(c0File, &ok0);
    if (ok0 && !cached0.empty()) {
        m_initialChunk0 = std::move(cached0);
        Util::postToMain(stepDone);
    } else {
        HttpRequest req;
        req.url = resolveRelativeUrl(m_buildUrl, m_cardsPath + "000.bin");
        req.timeoutMs = NetworkTimeoutMs;
        req.followRedirects = true;
        Http::async(std::move(req), [this, weak, gen, c0File, stepDone](HttpResponse res) {
            if (weak.expired() || gen != m_generation) return;
            if (res.ok() && !res.body.empty()) {
                Util::writeFileAtomic(c0File, res.body);
                m_initialChunk0 = std::move(res.body);
            }
            stepDone();
        });
    }

    // 2. Titles (maps.json)
    if (!m_titlesPath.empty()) {
        std::string tFile = cacheDir() + "/" + kindPrefix() + "-" + m_build + "-maps.json";
        bool okT = false;
        std::string cachedT = Util::readFile(tFile, &okT);
        auto parseTitles = [this](const std::string &raw) {
            auto arr = nlohmann::json::parse(raw, nullptr, false);
            if (arr.is_array()) {
                m_mapTitles.clear();
                for (const auto &v : arr) m_mapTitles.push_back(v.is_string() ? v.get<std::string>() : "");
            }
        };
        if (okT && !cachedT.empty()) {
            parseTitles(cachedT);
            Util::postToMain(stepDone);
        } else {
            HttpRequest req;
            req.url = resolveRelativeUrl(m_buildUrl, m_titlesPath);
            req.timeoutMs = NetworkTimeoutMs;
            req.followRedirects = true;
            Http::async(std::move(req), [this, weak, gen, tFile, parseTitles, stepDone](HttpResponse res) {
                if (weak.expired() || gen != m_generation) return;
                if (res.ok() && !res.body.empty()) {
                    Util::writeFileAtomic(tFile, res.body);
                    parseTitles(res.body);
                }
                stepDone();
            });
        }
    }

    // 3. Meta JSON
    if (!m_metaUrl.empty()) {
        std::string mFile = cacheDir() + "/" + kindPrefix() + "-" + m_build + "-meta.json";
        bool okM = false;
        std::string cachedM = Util::readFile(mFile, &okM);
        auto parseMeta = [this](const std::string &raw) -> bool {
            auto j = nlohmann::json::parse(raw, nullptr, false);
            if (!j.is_object()) return false;
            if (JsonUtil::get(j, "build", "") != m_build) return false;
            if (j.contains("rows") && j["rows"].is_object()) m_metaRows = j["rows"];
            else if (j.contains("items") && j["items"].is_object()) m_metaRows = j["items"];
            return true;
        };
        if (okM && !cachedM.empty() && parseMeta(cachedM)) {
            Util::postToMain(stepDone);
        } else {
            HttpRequest req;
            req.url = m_metaUrl;
            req.timeoutMs = NetworkTimeoutMs;
            req.followRedirects = true;
            Http::async(std::move(req), [this, weak, gen, mFile, parseMeta, stepDone](HttpResponse res) {
                if (weak.expired() || gen != m_generation) return;
                if (res.ok() && !res.body.empty() && parseMeta(res.body)) {
                    Util::writeFileAtomic(mFile, res.body);
                }
                stepDone();
            });
        }
    }
}

void ArchiveBrowser::finishCardInitialLoad() {
    if (m_initialChunk0.empty()) {
        m_loading = false;
        setStatus(I18n::tr("ArchiveBrowser", "Could not load archive data."));
        return;
    }
    parseCardChunk(0, m_initialChunk0);
    m_initialChunk0.clear();
    m_loadedCardChunks = 1;
    rebuildCardMetaAndTypes();
    m_loading = false;
    m_loaded = true;
    applyFilter();
}

void ArchiveBrowser::loadCardChunk(int chunkIdx) {
    if (m_loadingChunk || chunkIdx * m_cardsPerFile >= m_totalCards) return;
    m_loadingChunk = true;

    std::string name = hex3(chunkIdx) + ".bin";
    std::string cFile = cacheDir() + "/" + kindPrefix() + "-" + m_build + "-cards-" + name;
    bool ok = false;
    std::string cached = Util::readFile(cFile, &ok);
    if (ok && !cached.empty()) {
        parseCardChunk(chunkIdx, cached);
        m_loadedCardChunks = std::max(m_loadedCardChunks, chunkIdx + 1);
        m_loadingChunk = false;
        rebuildCardMetaAndTypes();
        applyFilter();
        return;
    }

    HttpRequest req;
    req.url = resolveRelativeUrl(m_buildUrl, m_cardsPath + name);
    req.timeoutMs = NetworkTimeoutMs;
    req.followRedirects = true;

    int gen = m_generation;
    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, gen, chunkIdx, cFile](HttpResponse res) {
        if (weak.expired() || gen != m_generation) return;
        m_loadingChunk = false;
        if (res.ok() && !res.body.empty()) {
            Util::writeFileAtomic(cFile, res.body);
            parseCardChunk(chunkIdx, res.body);
            m_loadedCardChunks = std::max(m_loadedCardChunks, chunkIdx + 1);
            rebuildCardMetaAndTypes();
            applyFilter();
            if (m_kind == Models && !Util::trim(gtk_entry_get_text(GTK_ENTRY(m_searchEntry))).empty() &&
                m_loadedCardChunks < ModelSearchChunks && m_loadedCardChunks * m_cardsPerFile < m_totalCards) {
                loadCardChunk(m_loadedCardChunks);
            }
        }
    });
}

void ArchiveBrowser::parseCardChunk(int chunkIdx, const std::string &bin) {
    const size_t rec = static_cast<size_t>(m_cardRecordSize);
    if (rec < 54) return;
    const size_t count = bin.size() / rec;
    const auto *base = reinterpret_cast<const uint8_t *>(bin.data());

    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = base + i * rec;
        int id = chunkIdx * m_cardsPerFile + static_cast<int>(i) + 1;

        // Check meta row & rating filter
        std::string metaName, metaType, metaDesc, metaRating, metaTags;
        std::string idKey = std::to_string(id);
        if (m_metaRows.is_object() && m_metaRows.contains(idKey) && m_metaRows[idKey].is_array()) {
            const auto &mr = m_metaRows[idKey];
            if (mr.size() > 0 && mr[0].is_string()) metaName = Util::trim(mr[0].get<std::string>());
            if (mr.size() > 1 && mr[1].is_string()) metaType = Util::toLower(Util::trim(mr[1].get<std::string>()));
            if (mr.size() > 2 && mr[2].is_string()) metaDesc = Util::trim(mr[2].get<std::string>());
            if (mr.size() > 4 && mr[4].is_string()) metaRating = Util::trim(mr[4].get<std::string>());
            if (mr.size() > 5 && mr[5].is_string()) metaTags = Util::trim(mr[5].get<std::string>());
        }
        if (!metaRating.empty()) continue;

        Entry e;
        e.id = id;
        e.sha256 = bytesToHex(p, 32);
        e.maps = readLeU32(p + 32);
        e.cubes = readLeU32(p + 36);

        uint16_t mapIdx = 0;
        if (m_kind == Avatars || m_kind == Items) {
            e.sources = p[40];
            e.hasImage = p[41] != 0;
            e.pack = readLeU16(p + 42);
            e.offset = readLeU32(p + 44);
            e.length = readLeU32(p + 48);
            mapIdx = readLeU16(p + 52);
        } else {
            float sc = readLeF32(p + 40);
            e.scale = (std::isfinite(sc) && sc > 0.0f) ? (std::round(sc * 10000.0) / 10000.0) : 0.0;
            e.hasImage = p[44] != 0;
            e.pack = readLeU16(p + 45);
            e.offset = readLeU32(p + 47);
            e.length = readLeU32(p + 51);
            mapIdx = readLeU16(p + 55);
        }

        if (mapIdx < m_mapTitles.size()) e.mapTitle = m_mapTitles[mapIdx];
        e.type = (m_kind == Items) ? itemCategorySingular(e.sources) : metaType;
        e.desc = metaDesc;
        e.tags = metaTags;
        if (!metaName.empty()) e.name = metaName;
        else if (!e.mapTitle.empty()) e.name = e.mapTitle;
        else e.name = I18n::fmt(m_kind == Avatars ? I18n::tr("ArchiveBrowser", "Avatar %1")
                                                  : (m_kind == Items ? I18n::tr("ArchiveBrowser", "Item %1")
                                                                     : I18n::tr("ArchiveBrowser", "Model %1")),
                                std::to_string(id));

        e.searchText = Util::toLower(e.name + " " + e.type + " " + e.desc + " " + e.tags + " " +
                                     e.mapTitle + " " + idKey);
        m_entries.push_back(std::move(e));
    }
}

void ArchiveBrowser::rebuildCardMetaAndTypes() {
    if (m_kind == Maps || m_kind == Items) return;
    std::set<std::string> types;
    for (const auto &e : m_entries) {
        if (!e.type.empty()) types.insert(e.type);
    }
    int curIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_filterCombo));
    std::string curVal = (curIdx >= 0 && static_cast<size_t>(curIdx) < m_filterValues.size())
                             ? m_filterValues[static_cast<size_t>(curIdx)]
                             : "";

    m_populatingCombos = true;
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(m_filterCombo));
    m_filterValues = {""};
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), I18n::tr("ArchiveBrowser", "All types").c_str());
    int newIdx = 0;
    for (const auto &t : types) {
        m_filterValues.push_back(t);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_filterCombo), capitalizeFirst(t).c_str());
        if (t == curVal) newIdx = static_cast<int>(m_filterValues.size()) - 1;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(m_filterCombo), newIdx);
    m_populatingCombos = false;
}

std::string ArchiveBrowser::thumbnailUrlFor(const Entry &e) const {
    if (m_kind == Maps) {
        return e.image.empty() ? std::string{} : (m_imagesUrl + e.image + ".jpg");
    }
    if (!e.hasImage || e.sha256.empty()) return {};
    return resolveRelativeUrl(m_buildUrl, m_imagePath + e.sha256 + ".png");
}

void ArchiveBrowser::applyFilter() {
    std::string q = Util::toLower(Util::trim(gtk_entry_get_text(GTK_ENTRY(m_searchEntry))));
    auto words = Util::splitWhitespace(q);

    int fIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_filterCombo));
    std::string filterVal = (fIdx >= 0 && static_cast<size_t>(fIdx) < m_filterValues.size())
                                ? m_filterValues[static_cast<size_t>(fIdx)]
                                : "";

    std::string yearVal;
    if (m_yearCombo) {
        int yIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_yearCombo));
        if (yIdx >= 0 && static_cast<size_t>(yIdx) < m_yearValues.size()) {
            yearVal = m_yearValues[static_cast<size_t>(yIdx)];
        }
    }

    int sIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_sortCombo));
    std::string sortVal = (sIdx >= 0 && static_cast<size_t>(sIdx) < m_sortValues.size())
                              ? m_sortValues[static_cast<size_t>(sIdx)]
                              : m_sortValues.front();

    m_filtered.clear();
    for (size_t i = 0; i < m_entries.size(); ++i) {
        const auto &e = m_entries[i];
        if (!filterVal.empty()) {
            if (m_kind == Maps && e.site != filterVal) continue;
            if (m_kind == Items && std::to_string(e.sources) != filterVal) continue;
            if ((m_kind == Avatars || m_kind == Models) && e.type != filterVal) continue;
        }
        if (!yearVal.empty() && !Util::startsWith(e.published, yearVal)) continue;
        bool ok = true;
        for (const auto &w : words) {
            if (e.searchText.find(w) == std::string::npos) { ok = false; break; }
        }
        if (ok) m_filtered.push_back(i);
    }

    std::sort(m_filtered.begin(), m_filtered.end(), [&](size_t ia, size_t ib) {
        const auto &a = m_entries[ia];
        const auto &b = m_entries[ib];
        if (m_kind == Maps) {
            if (sortVal == "plays") return a.plays != b.plays ? a.plays > b.plays : a.likes > b.likes;
            if (sortVal == "likes") return a.likes != b.likes ? a.likes > b.likes : a.plays > b.plays;
            if (sortVal == "new") return a.published != b.published ? a.published > b.published : a.plays > b.plays;
            return Util::toLower(a.name) < Util::toLower(b.name);
        }
        if (sortVal == "popular") return a.maps != b.maps ? a.maps > b.maps : a.id < b.id;
        if (sortVal == "cubes") return a.cubes != b.cubes ? a.cubes > b.cubes : a.maps > b.maps;
        return Util::toLower(a.name) < Util::toLower(b.name);
    });

    m_grid->clear();
    m_thumbQueue.clear();
    m_shownCount = 0;

    if (m_loaded && m_filtered.empty()) {
        setStatus(I18n::tr("ArchiveBrowser", "No matching items."));
    } else if (m_loaded) {
        setStatus({});
    }

    appendPage();
    updateSelection();
}

void ArchiveBrowser::appendPage() {
    if (!m_placeholder) {
        int pw = (m_kind == Maps) ? TileGrid::WideImageW : TileGrid::SquareImageW;
        int ph = (m_kind == Maps) ? TileGrid::WideImageH : TileGrid::SquareImageH;
        m_placeholder = ImageUtil::placeholder(pw, ph, Theme::dark());
    }

    size_t target = std::min(m_filtered.size(), m_shownCount + PageSize);
    while (m_shownCount < target) {
        size_t entryIdx = m_filtered[m_shownCount++];
        const auto &e = m_entries[entryIdx];

        TileItem it;
        it.id = static_cast<int>(entryIdx);
        it.key = std::to_string(e.id);
        it.title = e.name;

        if (m_kind == Maps) {
            std::vector<std::string> subParts;
            if (!e.author.empty()) subParts.push_back(e.author);
            if (e.plays > 0) subParts.push_back(Util::formatInt(e.plays) + " plays");
            else if (e.size > 0) subParts.push_back(Util::formatBytes(e.size));
            if (e.published.size() >= 4) subParts.push_back(e.published.substr(0, 4));
            it.subtitle = Util::join(subParts, " \xC2\xB7 ");
            it.tooltip = e.name + "\n" + it.subtitle;
        } else {
            std::vector<std::string> subParts;
            if (!e.type.empty()) subParts.push_back(capitalizeFirst(e.type));
            if (e.maps > 0) subParts.push_back(I18n::trn("ArchiveBrowser", "%n map(s)", static_cast<int>(e.maps)));
            else subParts.push_back(Util::formatInt(e.cubes) + " cubes");
            it.subtitle = Util::join(subParts, " \xC2\xB7 ");
            it.tooltip = e.name + "\n" + it.subtitle;
        }

        std::string thumbUrl = thumbnailUrlFor(e);
        auto cacheIt = m_thumbCache.find(thumbUrl);
        if (!thumbUrl.empty() && cacheIt != m_thumbCache.end() && cacheIt->second) {
            it.pixbuf = refPixbuf(cacheIt->second.get());
        } else {
            it.pixbuf = refPixbuf(m_placeholder.get());
        }

        size_t tileIdx = m_grid->addItem(std::move(it));
        if (!thumbUrl.empty() && cacheIt == m_thumbCache.end()) {
            queueThumbnail(tileIdx, thumbUrl);
        }
    }

    m_grid->rebuildLayout();
    pumpThumbnails();
}

void ArchiveBrowser::queueThumbnail(size_t tileIdx, const std::string &url) {
    m_thumbQueue.emplace_back(tileIdx, url);
}

void ArchiveBrowser::pumpThumbnails() {
    while (m_activeThumbs < MaxConcurrentThumbnails && !m_thumbQueue.empty()) {
        auto [tileIdx, url] = m_thumbQueue.front();
        m_thumbQueue.pop_front();
        ++m_activeThumbs;

        HttpRequest req;
        req.url = url;
        req.timeoutMs = ThumbnailTimeoutMs;
        req.followRedirects = true;

        int gen = m_generation;
        std::weak_ptr<bool> weak = m_alive;
        Http::async(std::move(req), [this, weak, gen, tileIdx, url](HttpResponse res) {
            if (weak.expired()) return;
            m_activeThumbs = std::max(0, m_activeThumbs - 1);
            if (gen == m_generation && res.ok() && !res.body.empty()) {
                int tw = (m_kind == Maps) ? TileGrid::WideImageW : TileGrid::SquareImageW;
                int th = (m_kind == Maps) ? TileGrid::WideImageH : TileGrid::SquareImageH;
                if (auto dec = ImageUtil::decodeAny(res.body)) {
                    if (auto cov = ImageUtil::coverScale(dec.get(), tw, th)) {
                        PixbufPtr finalPb = (m_kind == Maps)
                                                ? std::move(cov)
                                                : ImageUtil::compositeOverBackdrop(cov.get(), tw, th, Theme::dark());
                        if (finalPb) {
                            if (m_thumbCache.size() >= MaxCachedThumbnails) m_thumbCache.clear();
                            m_thumbCache[url] = refPixbuf(finalPb.get());
                            if (tileIdx < m_grid->count()) {
                                m_grid->setItemPixbuf(tileIdx, std::move(finalPb));
                            }
                        }
                    }
                }
            }
            pumpThumbnails();
        });
    }
}

void ArchiveBrowser::updateSelection() {
    auto sel = m_grid->selectedIndices();
    if (sel.empty()) {
        gtk_label_set_text(GTK_LABEL(m_selectedLabel), "");
        gtk_label_set_text(GTK_LABEL(m_detailLabel), "");
        std::string btnLbl = (m_kind == Maps) ? I18n::tr("ArchiveBrowser", "Add to my worlds")
                                              : (m_kind == Avatars) ? I18n::tr("ArchiveBrowser", "Add to my avatars")
                                                                    : I18n::tr("ArchiveBrowser", "Add to my inventory");
        gtk_button_set_label(GTK_BUTTON(m_addBtn), btnLbl.c_str());
        gtk_widget_set_sensitive(m_addBtn, FALSE);
        return;
    }

    gtk_widget_set_sensitive(m_addBtn, m_importing ? FALSE : TRUE);

    if (sel.size() == 1) {
        const auto &e = m_entries[static_cast<size_t>(m_grid->item(sel[0]).id)];
        gtk_label_set_text(GTK_LABEL(m_selectedLabel), e.name.c_str());
        std::vector<std::string> detail;
        if (m_kind == Maps) {
            if (!e.author.empty()) detail.push_back("by " + e.author);
            if (e.size > 0) detail.push_back(Util::formatBytes(e.size));
            if (e.published.size() >= 4) detail.push_back(e.published.substr(0, 4));
        } else {
            if (!e.type.empty()) detail.push_back(capitalizeFirst(e.type));
            if (m_kind == Models && e.scale > 0.0) detail.push_back("scale " + formatScale(e.scale));
            detail.push_back(Util::formatInt(e.cubes) + " cubes");
        }
        gtk_label_set_text(GTK_LABEL(m_detailLabel), Util::join(detail, " \xC2\xB7 ").c_str());

        std::string btnLbl = (m_kind == Maps) ? I18n::tr("ArchiveBrowser", "Add to my worlds")
                                              : (m_kind == Avatars) ? I18n::tr("ArchiveBrowser", "Add to my avatars")
                                                                    : I18n::tr("ArchiveBrowser", "Add to my inventory");
        gtk_button_set_label(GTK_BUTTON(m_addBtn), btnLbl.c_str());
    } else {
        int n = static_cast<int>(sel.size());
        std::string countLbl = (m_kind == Maps) ? I18n::trn("ArchiveBrowser", "%n maps selected", n)
                                                : (m_kind == Avatars) ? I18n::trn("ArchiveBrowser", "%n avatars selected", n)
                                                                      : (m_kind == Items ? I18n::trn("ArchiveBrowser", "%n items selected", n)
                                                                                         : I18n::trn("ArchiveBrowser", "%n models selected", n));
        std::string btnLbl = (m_kind == Maps) ? I18n::trn("ArchiveBrowser", "Add %n map(s)", n)
                                              : (m_kind == Avatars) ? I18n::trn("ArchiveBrowser", "Add %n avatar(s)", n)
                                                                    : (m_kind == Items ? I18n::trn("ArchiveBrowser", "Add %n item(s)", n)
                                                                                       : I18n::trn("ArchiveBrowser", "Add %n model(s)", n));
        gtk_label_set_text(GTK_LABEL(m_selectedLabel), countLbl.c_str());
        gtk_label_set_text(GTK_LABEL(m_detailLabel), "");
        gtk_button_set_label(GTK_BUTTON(m_addBtn), btnLbl.c_str());
    }
}

void ArchiveBrowser::setSearchText(const std::string &text) {
    Util::cancelTimer(m_searchTimer);
    gtk_entry_set_text(GTK_ENTRY(m_searchEntry), text.c_str());
    Util::cancelTimer(m_searchTimer);
    applyFilter();
}

void ArchiveBrowser::setFilterValue(const std::string &val) {
    for (size_t i = 0; i < m_filterValues.size(); ++i) {
        if (m_filterValues[i] == val) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(m_filterCombo), static_cast<gint>(i));
            return;
        }
    }
}

void ArchiveBrowser::setYearValue(const std::string &val) {
    if (!m_yearCombo) return;
    for (size_t i = 0; i < m_yearValues.size(); ++i) {
        if (m_yearValues[i] == val) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(m_yearCombo), static_cast<gint>(i));
            return;
        }
    }
}

void ArchiveBrowser::setSortValue(const std::string &val) {
    for (size_t i = 0; i < m_sortValues.size(); ++i) {
        if (m_sortValues[i] == val) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(m_sortCombo), static_cast<gint>(i));
            return;
        }
    }
}

std::string ArchiveBrowser::addButtonLabel() const {
    return m_addBtn ? gtk_button_get_label(GTK_BUTTON(m_addBtn)) : "";
}

void ArchiveBrowser::clickAdd() {
    if (m_importing) return;
    auto sel = m_grid->selectedIndices();
    if (sel.empty()) return;
    std::vector<size_t> entryIndices;
    for (size_t ti : sel) entryIndices.push_back(static_cast<size_t>(m_grid->item(ti).id));
    importEntries(entryIndices);
}

void ArchiveBrowser::importEntries(const std::vector<size_t> &entryIndices) {
    if (m_kind == Maps) {
        requestMapDetails(entryIndices);
        return;
    }
    for (size_t ei : entryIndices) {
        const auto &e = m_entries[ei];
        ImportRequest req;
        req.kind = (m_kind == Avatars) ? "avatar" : (m_kind == Items ? "item" : "model");
        req.name = e.name;
        req.sha256 = e.sha256;
        req.offset = e.offset;
        req.length = e.length;
        if (m_kind == Models && e.scale > 0.0) req.scale = formatScale(e.scale);
        req.urls.push_back(resolveRelativeUrl(m_buildUrl, "packs/" + hex3(e.pack) + ".bin"));
        if (onImportRequested) onImportRequested(req, thumbnailUrlFor(e));
    }
}

void ArchiveBrowser::requestMapDetails(const std::vector<size_t> &entryIndices) {
    std::set<int> neededChunks;
    for (size_t ei : entryIndices) {
        int chunk = m_entries[ei].position / m_detailsPerFile;
        if (m_mapDetails.find(chunk) == m_mapDetails.end()) neededChunks.insert(chunk);
    }

    auto emitAll = [this](const std::vector<size_t> &indices) {
        static const std::regex shaRe("^[0-9a-f]{64}$");
        for (size_t ei : indices) {
            const auto &e = m_entries[ei];
            int chunk = e.position / m_detailsPerFile;
            int localPos = e.position % m_detailsPerFile;
            auto it = m_mapDetails.find(chunk);
            if (it == m_mapDetails.end() || !it->second.is_array() ||
                static_cast<size_t>(localPos) >= it->second.size()) {
                if (indices.size() == 1) {
                    GtkUtil::warningBox(parentWindow(), I18n::tr("ArchiveBrowser", "Archive"),
                                        I18n::tr("ArchiveBrowser", "Could not fetch map download details."));
                }
                continue;
            }
            const auto &item = it->second[static_cast<size_t>(localPos)];
            if (!item.is_array() || item.size() < 4 || !item[3].is_array() || item[3].empty()) continue;
            const auto &latestVer = item[3][0];
            if (!latestVer.is_array() || latestVer.size() < 6) continue;

            std::string sha = latestVer[3].is_string() ? Util::toLower(latestVer[3].get<std::string>()) : "";
            if (!sha.empty() && !std::regex_match(sha, shaRe)) sha.clear();

            ImportRequest req;
            req.kind = "map";
            req.name = e.name;
            req.published = e.published;
            req.sha256 = sha;
            if (latestVer[5].is_array()) {
                for (const auto &u : latestVer[5]) {
                    if (u.is_string() && Util::startsWithI(u.get<std::string>(), "https://")) {
                        req.urls.push_back(u.get<std::string>());
                    }
                }
            }
            if (req.urls.empty()) {
                if (indices.size() == 1) {
                    GtkUtil::warningBox(parentWindow(), I18n::tr("ArchiveBrowser", "Archive"),
                                        I18n::tr("ArchiveBrowser", "This archived map has no download links."));
                }
                continue;
            }
            if (onImportRequested) onImportRequested(req, thumbnailUrlFor(e));
        }
    };

    if (neededChunks.empty()) {
        emitAll(entryIndices);
        return;
    }

    m_importing = true;
    updateSelection();

    auto remaining = std::make_shared<int>(static_cast<int>(neededChunks.size()));
    int gen = m_generation;
    std::weak_ptr<bool> weak = m_alive;

    for (int chunk : neededChunks) {
        HttpRequest req;
        req.url = resolveRelativeUrl(m_buildUrl, m_detailsPath + hex3(chunk) + ".json");
        req.timeoutMs = NetworkTimeoutMs;
        req.followRedirects = true;

        Http::async(std::move(req), [this, weak, gen, chunk, remaining, entryIndices, emitAll](HttpResponse res) {
            if (weak.expired() || gen != m_generation) return;
            if (res.ok()) {
                auto j = nlohmann::json::parse(res.body, nullptr, false);
                if (j.is_object() && j.contains("rows") && j["rows"].is_array()) {
                    m_mapDetails[chunk] = std::move(j["rows"]);
                } else if (j.is_array()) {
                    m_mapDetails[chunk] = std::move(j);
                }
            }
            if (--(*remaining) == 0) {
                m_importing = false;
                updateSelection();
                emitAll(entryIndices);
            }
        });
    }
}

void ArchiveBrowser::showContextMenu(int idx, GdkEventButton *event) {
    GtkWidget *menu = gtk_menu_new();
    if (idx < 0) {
        GtkUtil::addMenuItem(menu, I18n::tr("ArchiveBrowser", "Refresh"), [this]() { reload(); });
        GtkUtil::popupMenu(menu, event);
        return;
    }

    auto sel = m_grid->selectedIndices();
    GtkUtil::addMenuItem(menu, addButtonLabel(), [this]() { clickAdd(); }, !m_importing);

    if (sel.size() == 1) {
        const auto &e = m_entries[static_cast<size_t>(m_grid->item(sel[0]).id)];
        if (m_kind == Maps && e.published.size() >= 4) {
            std::string yr = e.published.substr(0, 4);
            std::string pub = e.published;
            std::string name = e.name;
            GtkUtil::addMenuItem(
                menu,
                I18n::fmt(I18n::tr("ArchiveBrowser", "Download matching client (%1)..."), yr),
                [this, pub, name]() {
                    if (onClientForYearRequested) onClientForYearRequested(pub, name);
                });
        }
        GtkUtil::addMenuSeparator(menu);
        std::string nameCopy = e.name;
        GtkUtil::addMenuItem(menu, I18n::tr("ArchiveBrowser", "Copy name"),
                             [nameCopy]() { GtkUtil::copyText(nameCopy); });
        if (m_kind == Maps && !e.author.empty()) {
            std::string author = e.author;
            GtkUtil::addMenuItem(
                menu, I18n::fmt(I18n::tr("ArchiveBrowser", "More by %1"), author),
                [this, author]() { setSearchText(author); });
        }
        std::string section = (m_kind == Maps) ? "maps" : (m_kind == Avatars ? "avatars" : (m_kind == Items ? "items" : "models"));
        std::string qParam = e.id > 0 ? std::to_string(e.id) : e.name;
        std::string webUrl = "https://openkogama.org/" + section + "/?q=" + Util::urlEncode(qParam);
        GtkUtil::addMenuItem(menu, I18n::tr("ArchiveBrowser", "Open on openkogama.org"),
                             [webUrl]() { Util::openExternalUrl(webUrl); });
    }
    GtkUtil::popupMenu(menu, event);
}
