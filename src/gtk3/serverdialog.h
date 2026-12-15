#pragma once

#include "admintabs.h"
#include "pluginspage.h"
#include "core/imageutil.h"

#include <gtk/gtk.h>

#include <memory>
#include <string>

class ServerDialog {
public:
    explicit ServerDialog(GtkWindow *parent);
    ~ServerDialog();

    bool run();

private:
    GtkWidget *buildGeneralPage();
    GtkWidget *buildAdvancedPage();
    void load();
    void updatePicturePreview();
    void choosePicture();
    void removePicture();
    bool save();
    void setStatus(const std::string &msg);
    void onTabSwitched(int pageIndex);

    GtkWidget *m_dialog = nullptr;
    GtkWidget *m_notebook = nullptr;
    GtkWidget *m_adminStatus = nullptr;
    GtkWidget *m_statusLabel = nullptr;
    GtkWidget *m_saveBtn = nullptr;

    // General tab
    GtkWidget *m_titleEntry = nullptr;
    GtkWidget *m_pictureImg = nullptr;
    GtkWidget *m_pictureLbl = nullptr;
    GtkWidget *m_removePicBtn = nullptr;
    GtkWidget *m_publicCheck = nullptr;
    GtkWidget *m_accountsCombo = nullptr;
    GtkWidget *m_joinModeCombo = nullptr;
    GtkWidget *m_keepCheck = nullptr;
    GtkWidget *m_mixedCheck = nullptr;
    GtkWidget *m_rulesView = nullptr;

    // Advanced tab
    GtkWidget *m_acCrashCheck = nullptr;
    GtkWidget *m_acSpamCheck = nullptr;
    GtkWidget *m_acSpoofCheck = nullptr;
    GtkWidget *m_acBuildCheck = nullptr;
    GtkWidget *m_pSettingsCheck = nullptr;
    GtkWidget *m_pAvatarsCheck = nullptr;
    GtkWidget *m_pInventoryCheck = nullptr;

    std::unique_ptr<AdminTabs> m_adminTabs;
    std::unique_ptr<PluginsPage> m_pluginsPage;

    PixbufPtr m_newPicture;
    std::string m_existingPicPath;
    bool m_dropPicture = false;
    bool m_fileEdited = false;
};
