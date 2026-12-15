#pragma once

#include "settings.h"
#include "tilegrid.h"
#include "tunnel.h"
#include "core/process.h"
#include "core/util.h"

#include <gtk/gtk.h>
#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class ServersPage {
public:
    ServersPage();
    ~ServersPage();

    GtkWidget *widget() const { return m_root; }

    void setCanJoin(bool enabled);
    bool canJoin() const { return m_canJoin; }

    void refresh();
    void setPublicTab(bool pub);
    bool isPublicTab() const { return m_publicTab; }

    void showFound(const std::string &address, const nlohmann::json &info);
    void probeThrough(const std::string &address, const std::string &base, int world = 0);

    bool isPublic(const std::string &address) const;
    std::string titleOf(const std::string &address) const;
    std::vector<std::string> clientsOf(const std::string &address) const;
    void reportPlaying(const std::shared_ptr<ChildProcess> &game, const std::string &address);

    // Public helpers for UI and tests
    std::string selectedAddress() const;
    std::string selectedAddressLabel() const;
    size_t tileCount() const { return m_grid->count(); }
    const TileItem &tile(size_t idx) const { return m_grid->item(idx); }
    void selectIndex(int idx) { m_grid->selectIndex(idx); }
    bool joinEnabled() const;
    void clickJoin();
    void saveSelectedToMyServers();
    bool canSaveSelected() const;

    std::function<void(const std::string &address)> onJoinRequested;

private:
    struct PublicServer {
        std::string address;
        std::string title;
        int players = 0;
        bool hasThumbnail = false;
        std::vector<std::string> clients;
    };

    void load(const std::string &selectAddress = {});
    void filter();
    void updateSelection();
    void fetchPublicList();
    void probeSaved(const std::string &address);
    void probeCode(const std::string &address);
    void fetchThumbnail(const std::string &address, const std::string &url, bool saveToSettings);
    void setStatus(const std::string &address, const std::string &status,
                   const std::vector<std::string> &clients = {}, bool overrideClients = false);
    void addServerDialog();
    void joinWithCodeDialog();
    void keepServer(const std::string &name, const std::string &address);
    void removeSelectedServer();
    void copyAddress();
    void showContextMenu(int idx, GdkEventButton *event);
    void updateTabChrome();
    void retranslate();
    bool isSaved(const std::string &address) const;
    GtkWindow *parentWindow() const;

    GtkWidget *m_root = nullptr;
    GtkWidget *m_publicTabBtn = nullptr;
    GtkWidget *m_savedTabBtn = nullptr;
    GtkWidget *m_publicTabLabel = nullptr;
    GtkWidget *m_publicTabIcon = nullptr;
    GtkWidget *m_savedTabLabel = nullptr;
    GtkWidget *m_savedTabIcon = nullptr;
    GtkWidget *m_searchEntry = nullptr;
    GtkWidget *m_joinCodeBtn = nullptr;
    GtkWidget *m_addBtn = nullptr;
    GtkWidget *m_emptyLabel = nullptr;
    GtkWidget *m_selectedLabel = nullptr;
    GtkWidget *m_addressLabel = nullptr;
    GtkWidget *m_moreBtn = nullptr;
    GtkWidget *m_joinBtn = nullptr;

    std::unique_ptr<TileGrid> m_grid;

    bool m_publicTab = true;
    bool m_canJoin = false;
    bool m_publicLoaded = false;
    bool m_publicFailed = false;
    bool m_switchingTab = false;

    std::vector<PublicServer> m_publicServers;
    std::unordered_map<std::string, std::string> m_thumbnails; // address -> PNG bytes
    std::unordered_map<std::string, std::string> m_statuses;
    std::unordered_map<std::string, std::vector<std::string>> m_clients;
    std::set<std::string> m_pending;
    std::vector<std::shared_ptr<Tunnel>> m_activeTunnels;

    unsigned int m_refreshTimer = 0;
    int m_themeListenerId = 0;
    int m_langListenerId = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
