#pragma once

#include "tunnel.h"
#include "core/util.h"

#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <string>

class ShareBar {
public:
    ShareBar();
    ~ShareBar();

    GtkWidget *widget() const { return m_box; }

    void share(int world, const std::string &name, const std::string &version);
    void setVersion(const std::string &version);
    void restart();
    void stop();

    int players() const { return m_players; }
    int hostedWorld() const { return m_world; }
    bool isVisible() const;
    std::string codeText() const { return m_codeText; }
    std::string statusText() const;

    // For unit tests
    void clickStop();

    std::function<void(int world)> onHostedWorldChanged;
    std::function<void()> onSettingsRequested;
    std::function<void(const std::string &address, const std::string &title)> onListed;

private:
    void startTunnel();
    void updateUi(bool live, bool failed, const std::string &error = {});
    void uploadThumbnail(int retriesLeft);
    void leavePublicList(const std::string &secret);

    GtkWidget *m_box = nullptr;
    GtkWidget *m_textLbl = nullptr;
    GtkWidget *m_codeLbl = nullptr;
    GtkWidget *m_infoLbl = nullptr;
    GtkWidget *m_copyBtn = nullptr;
    GtkWidget *m_newCodeBtn = nullptr;
    GtkWidget *m_settingsBtn = nullptr;
    GtkWidget *m_stopBtn = nullptr;

    std::shared_ptr<Tunnel> m_tunnel;
    int m_world = 0;
    std::string m_name;
    std::string m_version;
    std::string m_codeText;
    std::string m_secret;
    bool m_listed = false;
    int m_players = 0;

    unsigned int m_slowTimer = 0;
    unsigned int m_copyResetTimer = 0;
    unsigned int m_thumbRetryTimer = 0;
    unsigned int m_thumbRefreshTimer = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
