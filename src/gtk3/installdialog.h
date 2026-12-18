#pragma once

#include <gtk/gtk.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct VersionInfo {
    std::string id;
    std::string version;
    std::string unityVersion;
    int64_t timestamp = 0;
    bool il2cpp = false;
    int64_t zipSize = 0;
    int64_t unpackedSize = 0;
    std::string sha256;
    std::vector<std::string> urls;
};

class InstallDialog {
public:
    explicit InstallDialog(GtkWindow *parent, const std::string &versionsJson);
    ~InstallDialog();

    bool run();

    std::vector<VersionInfo> selectedVersions() const;
    VersionInfo selectedVersion() const;
    std::string instanceName() const;

    static std::vector<VersionInfo> parse(const std::string &versionsJson);
    static int yearOf(const VersionInfo &v);
    static std::optional<VersionInfo> bestForDate(const std::vector<VersionInfo> &versions,
                                                  const std::string &isoDate);

private:
    void populate();
    void updateDetails();

    GtkWidget *m_dialog = nullptr;
    GtkWidget *m_searchEntry = nullptr;
    GtkWidget *m_treeView = nullptr;
    GtkListStore *m_store = nullptr;
    GtkTreeModelFilter *m_filter = nullptr;
    GtkWidget *m_nameEntry = nullptr;
    GtkWidget *m_okBtn = nullptr;

    GtkWidget *m_versionVal = nullptr;
    GtkWidget *m_releasedVal = nullptr;
    GtkWidget *m_unityVal = nullptr;
    GtkWidget *m_backendVal = nullptr;
    GtkWidget *m_downloadVal = nullptr;
    GtkWidget *m_installedVal = nullptr;
    GtkWidget *m_shaVal = nullptr;

    std::vector<VersionInfo> m_versions;
    std::string m_filterText;
    std::vector<VersionInfo> m_chosen;
    std::string m_chosenName;
};
