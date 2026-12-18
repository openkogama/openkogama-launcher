#pragma once

#include "links.h"
#include "tilegrid.h"
#include "core/http.h"
#include "core/imageutil.h"
#include "core/util.h"

#include <gtk/gtk.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class ArchiveBrowser {
public:
    enum Kind { Maps, Avatars, Models, Items };

    explicit ArchiveBrowser(Kind kind);
    ~ArchiveBrowser();

    GtkWidget *widget() const { return m_root; }

    void setEndpoints(const std::string &archiveUrl, const std::string &metaUrl = {});
    void ensureLoaded();
    void reload();

    // Testable helpers
    size_t tileCount() const { return m_grid->count(); }
    const TileItem &tile(size_t idx) const { return m_grid->item(idx); }
    void selectIndex(int idx) { m_grid->selectIndex(idx); }
    void selectAll() { m_grid->selectAll(); }
    void setSearchText(const std::string &text);
    void setFilterValue(const std::string &val);
    void setYearValue(const std::string &val);
    void setSortValue(const std::string &val);
    std::vector<std::string> filterOptions() const { return m_filterValues; }
    std::vector<std::string> yearOptions() const { return m_yearValues; }
    std::string addButtonLabel() const;
    void clickAdd();

    std::function<void(const ImportRequest &request, const std::string &thumbnailUrl)> onImportRequested;
    std::function<void(const std::string &published, const std::string &mapName)> onClientForYearRequested;

private:
    struct Entry {
        int id = 0;
        int position = 0;
        std::string site;
        std::string name;
        std::string author;
        int64_t plays = 0;
        int64_t likes = 0;
        std::string published;
        std::string format;
        int64_t size = 0;
        std::string image;

        // Card-specific fields
        std::string sha256;
        uint32_t maps = 0;
        uint32_t cubes = 0;
        uint8_t sources = 0;
        double scale = 0.0;
        bool hasImage = false;
        uint16_t pack = 0;
        uint32_t offset = 0;
        uint32_t length = 0;
        std::string type;
        std::string desc;
        std::string tags;
        std::string mapTitle;

        std::string searchText;
    };

    void fetchLatest();
    void loadMapArchive();
    void parseMapIndex(const std::string &jsonBytes);
    void loadCardArchive();
    void loadCardChunk(int chunkIdx);
    void finishCardInitialLoad();
    void parseCardChunk(int chunkIdx, const std::string &bin);
    void rebuildCardMetaAndTypes();
    void applyFilter();
    void appendPage();
    void queueThumbnail(size_t tileIdx, const std::string &url);
    void pumpThumbnails();
    std::string thumbnailUrlFor(const Entry &e) const;
    void updateSelection();
    void importEntries(const std::vector<size_t> &entryIndices);
    void requestMapDetails(const std::vector<size_t> &entryIndices);
    void showContextMenu(int idx, GdkEventButton *event);
    void setStatus(const std::string &text);
    std::string cacheDir() const;
    std::string kindPrefix() const;
    void pruneCache() const;
    GtkWindow *parentWindow() const;

    Kind m_kind;
    std::string m_archiveUrl;
    std::string m_metaUrl;

    GtkWidget *m_root = nullptr;
    GtkWidget *m_searchEntry = nullptr;
    GtkWidget *m_filterCombo = nullptr;
    GtkWidget *m_yearCombo = nullptr;
    GtkWidget *m_sortCombo = nullptr;
    GtkWidget *m_statusLabel = nullptr;
    GtkWidget *m_selectedLabel = nullptr;
    GtkWidget *m_detailLabel = nullptr;
    GtkWidget *m_addBtn = nullptr;

    std::unique_ptr<TileGrid> m_grid;

    std::vector<std::string> m_filterValues;
    std::vector<std::string> m_yearValues;
    std::vector<std::string> m_sortValues;

    bool m_loaded = false;
    bool m_loading = false;
    bool m_importing = false;
    bool m_populatingCombos = false;
    int m_generation = 0;

    std::string m_build;
    std::string m_buildUrl;
    std::string m_indexPath = "index.json";
    std::string m_imagesUrl;
    std::string m_detailsPath = "details/";
    int m_detailsPerFile = 1024;

    // Cards archive config
    std::string m_cardsPath = "cards/";
    int m_cardRecordSize = 54;
    int m_cardsPerFile = 16384;
    int m_totalCards = 0;
    std::string m_titlesPath = "maps.json";
    std::string m_imagePath = "images/";
    int m_loadedCardChunks = 0;
    bool m_loadingChunk = false;
    int m_pendingInitialCardFetches = 0;
    std::string m_initialChunk0;
    std::vector<std::string> m_mapTitles;
    nlohmann::json m_metaRows = nlohmann::json::object();

    std::vector<Entry> m_entries;
    std::vector<size_t> m_filtered;
    size_t m_shownCount = 0;

    std::unordered_map<int, nlohmann::json> m_mapDetails;
    std::unordered_map<std::string, PixbufPtr> m_thumbCache;
    std::deque<std::pair<size_t, std::string>> m_thumbQueue;
    int m_activeThumbs = 0;
    PixbufPtr m_placeholder;

    unsigned int m_searchTimer = 0;
    int m_themeListenerId = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
