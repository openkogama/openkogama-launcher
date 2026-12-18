#pragma once

#include <gtk/gtk.h>

#include <functional>

class VersionPrompt {
public:
    enum Kind { Avatars, Inventory };

    explicit VersionPrompt(Kind kind);
    ~VersionPrompt();

    GtkWidget *widget() const { return m_root; }
    void setInstalled(bool installed);
    void retranslate();

    std::function<void()> onOpenRequested;
    std::function<void()> onAddRequested;

private:
    Kind m_kind;
    bool m_installed = false;
    GtkWidget *m_root = nullptr;
    GtkWidget *m_title = nullptr;
    GtkWidget *m_text = nullptr;
    GtkWidget *m_openBtn = nullptr;
    GtkWidget *m_addBtn = nullptr;
    int m_langListenerId = 0;
};
