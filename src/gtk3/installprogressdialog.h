#pragma once

#include "assetinstaller.h"
#include "installdialog.h"
#include "core/http.h"
#include "core/util.h"

#include <gtk/gtk.h>

#include <memory>
#include <string>

class InstallProgressDialog {
public:
    InstallProgressDialog(GtkWindow *parent, const VersionInfo &version, const std::string &name);
    ~InstallProgressDialog();

    bool run();
    std::string installedPath() const { return m_dest; }

private:
    void setProgress(int pct);
    void setStatus(const std::string &text);
    void startNextUrl();
    void startExtraction();
    void startAssets();
    void handleCancel();

    GtkWidget *m_dialog = nullptr;
    GtkWidget *m_progressBar = nullptr;
    GtkWidget *m_statusLabel = nullptr;
    GtkWidget *m_cancelBtn = nullptr;

    VersionInfo m_version;
    std::string m_name;
    size_t m_urlIndex = 0;
    std::string m_tempZip;
    std::string m_dest;
    int m_progress = 0;
    bool m_extracting = false;
    bool m_cancelled = false;
    bool m_accepted = false;

    std::shared_ptr<HttpHandle> m_http;
    std::shared_ptr<AssetInstaller> m_assets;
    unsigned int m_closeTimer = 0;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
