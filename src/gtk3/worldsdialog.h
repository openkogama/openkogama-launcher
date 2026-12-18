#pragma once

#include "links.h"
#include "tilegrid.h"
#include "core/process.h"
#include "core/util.h"

#include <gtk/gtk.h>

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class WorldsDialog {
public:
    WorldsDialog(const std::string &path, const std::string &exe,
                 const std::shared_ptr<ChildProcess> &server, GtkWindow *owner);
    ~WorldsDialog();

    GtkWidget *worldsPage() const { return m_worldsTab; }
    GtkWidget *avatarsPage() const { return m_avatarsTab; }
    GtkWidget *inventoryPage() const { return m_inventoryTab; }

    void setInstance(const std::string &path, const std::string &exe,
                     const std::shared_ptr<ChildProcess> &server, bool reloadWorlds = true);
    void setHostedWorld(int world);
    bool hasRunningGames() const;

    void showWorlds(int select = -1);
    void showAvatars(int select = 0);
    void showInventory(int select = 0);
    void refreshAfterImport(const std::string &kind, int select);
    void setArchiveThumbnail(int worldId, const std::string &thumbnailUrl);

    void stopServer();

    std::function<void(int world, const std::string &name, std::shared_ptr<ChildProcess> client)> onHostRequested;
    std::function<std::shared_ptr<ChildProcess>(int world, const std::string &name,
                                                const std::string &published, const std::string &mode)>
        onLaunchWorldRequested;

private:
    // Worlds
    void buildWorldsTab();
    void loadWorlds(int selectId = 0, bool refreshPictures = false);
    void filterWorlds();
    void updateWorldActions();
    void loadWorldThumbnail(int worldId);
    void checkRevision();
    void createWorldDialog();
    void importWorldsDialog();
    void exportSelectedWorlds();
    void renameWorld(int worldId, const std::string &newName);
    void togglePlatformer(int worldId, bool on);
    void chooseWorldPicture(int worldId);
    void uploadWorldThumbnail(int worldId, GdkPixbuf *pb);
    void deleteSelectedWorlds();
    void hostSelectedWorld();
    void showWorldMenu(int idx, GdkEventButton *event);
    void findArchiveThumbnail(int worldId, const std::string &data);
    void downloadArchiveThumbnail(int worldId, const std::string &url);

    // Avatars
    void buildAvatarsTab();
    void loadAvatars(int selectId = 0, bool refreshPictures = false);
    void filterAvatars();
    void updateAvatarActions();
    void loadAvatarPicture(int avatarId);
    void pumpAvatarPreviews();
    void useSelectedAvatar();
    void editSelectedAvatar();
    void importAvatarsDialog();
    void exportSelectedAvatars();
    void renameAvatar(int avatarId, const std::string &newName);
    void deleteSelectedAvatars();
    void showAvatarMenu(int idx, GdkEventButton *event);

    // Inventory
    void buildInventoryTab();
    void loadInventory(int selectId = 0, bool refreshPictures = false);
    void filterInventory();
    void updateInventoryActions();
    void pumpInventoryPreviews();
    void importModelsDialog();
    void scaleSelectedItem();
    void exportSelectedItems();
    void renameItem(int itemId, const std::string &newName);
    void deleteSelectedItems();
    void showItemMenu(int idx, GdkEventButton *event);

    // Shared helpers
    std::shared_ptr<ChildProcess> launch(const std::string &mode, int world);
    std::optional<std::string> askScaleDialog(const std::string &initial = "0.25");
    void exportBatch(const std::string &endpoint, const std::vector<std::pair<int, std::string>> &items,
                     const std::string &ext);
    void deleteBatch(const std::string &endpoint, const std::vector<int> &ids, std::function<void()> done);

    std::string m_path;
    std::string m_exe;
    std::string m_version;
    std::shared_ptr<ChildProcess> m_server;
    GtkWindow *m_owner = nullptr;
    bool m_hasAvatarEditor = true;
    int m_hostedWorld = 0;
    int m_revision = -1;
    std::unordered_map<int, std::string> m_worldPublished;
    std::vector<std::weak_ptr<ChildProcess>> m_clients;

    // Worlds tab widgets
    GtkWidget *m_worldsTab = nullptr;
    GtkWidget *m_worldSearch = nullptr;
    GtkWidget *m_worldStatus = nullptr;
    std::unique_ptr<TileGrid> m_worldsGrid;
    GtkWidget *m_selectedWorldLbl = nullptr;
    GtkWidget *m_moreWorldBtn = nullptr;
    GtkWidget *m_hostBtn = nullptr;
    GtkWidget *m_buildBtn = nullptr;
    GtkWidget *m_playBtn = nullptr;

    // Avatars tab widgets
    GtkWidget *m_avatarsTab = nullptr;
    GtkWidget *m_avatarSearch = nullptr;
    GtkWidget *m_avatarStatus = nullptr;
    std::unique_ptr<TileGrid> m_avatarsGrid;
    GtkWidget *m_selectedAvatarLbl = nullptr;
    GtkWidget *m_moreAvatarBtn = nullptr;
    GtkWidget *m_editAvatarBtn = nullptr;
    GtkWidget *m_useAvatarBtn = nullptr;
    int m_avatarGen = 0;
    std::deque<int> m_pendingAvatars;
    int m_activeAvatars = 0;

    // Inventory tab widgets
    GtkWidget *m_inventoryTab = nullptr;
    GtkWidget *m_invSearch = nullptr;
    GtkWidget *m_invStatus = nullptr;
    std::unique_ptr<TileGrid> m_invGrid;
    GtkWidget *m_selectedItemLbl = nullptr;
    GtkWidget *m_selectedItemDetail = nullptr;
    GtkWidget *m_moreItemBtn = nullptr;
    std::unordered_map<int, int> m_itemCategories;
    int m_invGen = 0;
    std::deque<int> m_pendingModels;
    int m_activeModels = 0;

    unsigned int m_revTimer = 0;
    int m_themeListenerId = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
