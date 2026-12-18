#pragma once

#include "assetinstaller.h"
#include "core/process.h"
#include "core/util.h"

#include <gtk/gtk.h>

#include <memory>
#include <string>

class LaunchDialog {
public:
    LaunchDialog(GtkWindow *parent, const std::string &version);
    ~LaunchDialog();

    bool run();
    std::shared_ptr<ChildProcess> server() const { return m_server; }

    static void stopServer(const std::shared_ptr<ChildProcess> &server);

private:
    void setProgress(int pct);
    void setStatus(const std::string &text);
    void fail(const std::string &message);
    void checkExistingServer();
    void startLocalServer(int excludePort = 0);
    void pollReady();

    GtkWidget *m_dialog = nullptr;
    GtkWidget *m_progressBar = nullptr;
    GtkWidget *m_statusLabel = nullptr;
    GtkWidget *m_cancelBtn = nullptr;

    std::string m_version;
    bool m_offline = false;
    bool m_retried = false;
    bool m_failed = false;
    bool m_cancelled = false;
    bool m_accepted = false;
    int m_progress = 0;
    int m_pollAttempts = 0;

    std::shared_ptr<AssetInstaller> m_assets;
    std::shared_ptr<ChildProcess> m_server;
    unsigned int m_pollTimer = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
