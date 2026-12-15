#pragma once

#include "core/util.h"

#include <gtk/gtk.h>

#include <string>

class AdminTabs {
public:
    AdminTabs(GtkNotebook *notebook, GtkWidget *statusLabel, GtkWindow *parentWindow);
    ~AdminTabs();

    void loadPlayers();
    void loadBans();
    void loadAdmins();
    void onTabSwitched(int pageIndex);

private:
    void updateButtons();
    void kickSelected();
    void banSelected();
    void unbanSelected();
    void addAdmin();
    void removeAdmin();
    void saveAdmins();
    void setStatus(const std::string &msg);

    GtkWindow *m_parentWindow = nullptr;
    GtkWidget *m_statusLabel = nullptr;

    GtkWidget *m_playersView = nullptr;
    GtkListStore *m_playersStore = nullptr;
    GtkWidget *m_kickBtn = nullptr;
    GtkWidget *m_banBtn = nullptr;

    GtkWidget *m_bansView = nullptr;
    GtkListStore *m_bansStore = nullptr;
    GtkWidget *m_unbanBtn = nullptr;

    GtkWidget *m_adminsView = nullptr;
    GtkListStore *m_adminsStore = nullptr;
    GtkWidget *m_addressEntry = nullptr;
    GtkWidget *m_addAdminBtn = nullptr;
    GtkWidget *m_removeAdminBtn = nullptr;

    int m_bansPageIndex = -1;
    unsigned int m_pollTimer = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
