#pragma once

#include "core/util.h"

#include <gtk/gtk.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

class EventPage {
public:
    EventPage();
    ~EventPage();

    GtkWidget *widget() const { return m_root; }
    void load();
    void onShown();
    bool available() const { return m_available; }
    void retranslate();

    std::function<void(bool available)> onAvailableChanged;

private:
    void present(const nlohmann::json &event);
    bool isOpen() const;
    void updateDeadline();
    void sendEntry();
    GtkWindow *parentWindow() const;

    GtkWidget *m_root = nullptr;
    GtkWidget *m_titleLbl = nullptr;
    GtkWidget *m_deadlineLbl = nullptr;
    GtkWidget *m_sendBtn = nullptr;
    GtkWidget *m_threadBtn = nullptr;
    GtkWidget *m_textLbl = nullptr;

    nlohmann::json m_event = nlohmann::json::object();
    std::optional<int64_t> m_endsUtc;
    std::string m_threadUrl;
    bool m_available = false;
    int m_langListenerId = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
