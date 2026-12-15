#pragma once

#include "core/util.h"

#include <gtk/gtk.h>

#include <string>
#include <vector>

class PluginsPage {
public:
    PluginsPage();
    ~PluginsPage();

    GtkWidget *widget() const { return m_root; }
    void onShown();

private:
    void refresh();
    void askServer(bool reload);
    void installFiles(const std::vector<std::string> &paths);
    void toggleRow(const std::string &pathStr);
    void removeSelected();
    void addPluginsDialog();
    void showContextMenu(GdkEventButton *event);
    GtkWindow *parentWindow() const;

    GtkWidget *m_root = nullptr;
    GtkWidget *m_emptyLabel = nullptr;
    GtkWidget *m_treeView = nullptr;
    GtkListStore *m_store = nullptr;
    GtkWidget *m_statusLabel = nullptr;
    bool m_filling = false;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
