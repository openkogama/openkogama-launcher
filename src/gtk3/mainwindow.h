#pragma once

#include "archivepage.h"
#include "downloadmanager.h"
#include "eventpage.h"
#include "installdialog.h"
#include "links.h"
#include "serverspage.h"
#include "sharebar.h"
#include "versionprompt.h"
#include "worldsdialog.h"
#include "core/process.h"
#include "core/util.h"

#include <gtk/gtk.h>

#include <array>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    GtkWindow *window() const { return GTK_WINDOW(m_window); }
    void show();
    void checkForUpdates();
    void skipStartupLaunch() { m_skipStartupLaunch = true; }
    void openLink(const std::string &link);

private:
    struct InstanceEntry {
        std::string path;
        std::string name;
        std::string version;
        std::string unityVersion;
    };

    struct RemoteClient {
        std::string instancePath;
        std::weak_ptr<ChildProcess> process;
    };

    void buildMenuBar(GtkWidget *root);
    void buildTabs(GtkWidget *root);
    void buildPlayTab();
    void buildVersionsWindow();
    void refreshTabStyling();
    void retranslate();

    void loadInstances(const std::string &selectPath = {});
    void filterInstances();
    void updatePlayPage();
    void updateInstanceActions();
    void updateDownloadsButton();

    void fetchVersionsCatalog(std::function<void(bool)> done = nullptr);
    void onInstallTriggered();
    void onLaunchTriggered();
    void onVersionComboChanged();
    bool launchInstance(const std::string &path);
    std::string prepareInstanceExe(const std::string &path);
    bool startLocalServer(const std::string &version);
    void wireWorldsDialog(const std::string &path, const std::string &exe,
                          const std::shared_ptr<ChildProcess> &server);

    void openVersionsWindow();
    void renameSelectedInstance();
    void duplicateSelectedInstance();
    void deleteSelectedInstance();
    void showInstanceContextMenu(GdkEventButton *event);

    void joinServer(const std::string &address);
    void joinCode(const std::string &code);
    std::string findCompatibleInstance(const std::vector<std::string> &clients) const;
    bool offerVersion(const std::vector<std::string> &clients, const std::string &title,
                      std::function<void()> retry);
    bool ensureNickname();
    bool hasRemoteGames() const;
    bool isInstanceInUse(const std::string &path) const;

    void openImport(const ImportRequest &request, bool askConfirm, const std::string &thumbnailUrl);
    bool offerMapClient(const std::string &published, const std::string &mapName, bool explicitRequest);
    std::shared_ptr<ChildProcess> launchWorldWithPicker(int worldId, const std::string &worldName,
                                                        const std::string &published, const std::string &mode);
    void editServerSettings();
    void waitForServerStopAndRestart();
    bool handleCloseRequest();

    std::string selectedInstancePath() const;
    const InstanceEntry *findInstance(const std::string &path) const;

    GtkWidget *m_window = nullptr;
    GtkWidget *m_fileMenuItem = nullptr;
    GtkWidget *m_helpMenuItem = nullptr;
    GtkWidget *m_addVersionMenuItem = nullptr;
    GtkWidget *m_versionsMenuItem = nullptr;
    GtkWidget *m_openWorldsMenuItem = nullptr;
    GtkWidget *m_settingsMenuItem = nullptr;
    GtkWidget *m_serverMenuItem = nullptr;
    GtkWidget *m_discordMenuItem = nullptr;
    GtkWidget *m_guideMenuItem = nullptr;
    GtkWidget *m_updatesMenuItem = nullptr;
    GtkWidget *m_termsMenuItem = nullptr;
    GtkWidget *m_privacyMenuItem = nullptr;
    GtkWidget *m_creditsMenuItem = nullptr;
    GtkWidget *m_aboutMenuItem = nullptr;

    GtkWidget *m_notebook = nullptr;
    std::array<GtkWidget *, 6> m_tabLabels{};
    std::array<GtkWidget *, 6> m_tabImages{};

    // Corner header widgets
    GtkWidget *m_versionCombo = nullptr;
    GtkWidget *m_addVersionBtn = nullptr;
    GtkWidget *m_downloadsBtn = nullptr;

    // Play tab (0)
    GtkWidget *m_playStack = nullptr;
    GtkWidget *m_welcomeTitle = nullptr;
    GtkWidget *m_welcomeDesc = nullptr;
    GtkWidget *m_openWorldsBtn = nullptr;
    GtkWidget *m_firstVersionBtn = nullptr;
    GtkWidget *m_worldsHostBox = nullptr;

    // Avatars (3) & Inventory (4) host tabs with VersionPrompt
    GtkWidget *m_avatarsStack = nullptr;
    GtkWidget *m_avatarsHostBox = nullptr;
    GtkWidget *m_inventoryStack = nullptr;
    GtkWidget *m_inventoryHostBox = nullptr;
    std::unique_ptr<VersionPrompt> m_avatarsPrompt;
    std::unique_ptr<VersionPrompt> m_inventoryPrompt;

    // Versions dialog (opened from File -> Versions...)
    GtkWidget *m_versionsWindow = nullptr;
    GtkWidget *m_versionSearch = nullptr;
    GtkWidget *m_versionStatus = nullptr;
    GtkWidget *m_noVersionsBox = nullptr;
    GtkWidget *m_noVersionsBtn = nullptr;
    GtkWidget *m_instancesScrolled = nullptr;
    GtkWidget *m_instancesView = nullptr;
    GtkListStore *m_instancesStore = nullptr;
    GtkTreeModelFilter *m_instancesFilter = nullptr;
    GtkWidget *m_selectedVerGroup = nullptr;
    GtkWidget *m_instNameLbl = nullptr;
    GtkWidget *m_instUnityLbl = nullptr;
    GtkWidget *m_moreVersionBtn = nullptr;
    GtkWidget *m_useVersionBtn = nullptr;

    // Owned components
    std::unique_ptr<ShareBar> m_share;
    std::unique_ptr<EventPage> m_event;
    std::unique_ptr<ServersPage> m_servers;
    std::unique_ptr<ArchivePage> m_archive;
    std::unique_ptr<WorldsDialog> m_worlds;
    std::unique_ptr<DownloadManager> m_downloads;
    std::unique_ptr<DownloadsPopup> m_downloadsPopup;

    std::vector<InstanceEntry> m_instances;
    std::string m_versionsJson;
    std::string m_activeInstancePath;
    std::string m_lastWorldVersion;
    std::string m_versionFilterText;
    std::shared_ptr<ChildProcess> m_localServer;
    std::set<std::string> m_checkedVersions;
    std::vector<RemoteClient> m_remoteClients;
    std::vector<RemoteClient> m_worldClients;

    bool m_localReady = false;
    bool m_installing = false;
    bool m_skipStartupLaunch = false;
    bool m_updatingCombo = false;
    int m_downloadsListenerId = 0;
    int m_themeListenerId = 0;
    int m_langListenerId = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
