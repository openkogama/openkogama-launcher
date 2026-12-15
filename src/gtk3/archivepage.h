#pragma once

#include "archivebrowser.h"
#include "links.h"

#include <gtk/gtk.h>

#include <array>
#include <functional>
#include <memory>
#include <string>

class ArchivePage {
public:
    ArchivePage();
    ~ArchivePage();

    GtkWidget *widget() const { return m_root; }
    void load();
    void retranslate();

    std::function<void(const ImportRequest &request, const std::string &thumbnailUrl)> onImportRequested;
    std::function<void(const std::string &published, const std::string &mapName)> onClientForYearRequested;

private:
    void selectKind(int idx);
    void refreshIcons();

    GtkWidget *m_root = nullptr;
    GtkWidget *m_stack = nullptr;
    std::array<GtkWidget *, 4> m_tabBtns{};
    std::array<GtkWidget *, 4> m_tabLabels{};
    std::array<GtkWidget *, 4> m_tabImgs{};
    std::array<std::unique_ptr<ArchiveBrowser>, 4> m_browsers;
    int m_current = 0;
    bool m_switching = false;
    int m_themeListenerId = 0;
    int m_langListenerId = 0;
};
