#include "installprogressdialog.h"
#include "paths.h"
#include "core/gtkutil.h"
#include "core/i18n.h"
#include "core/util.h"
#include "core/ziputil.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <thread>
#include <unistd.h>

InstallProgressDialog::InstallProgressDialog(GtkWindow *parent, const VersionInfo &version, const std::string &name)
    : m_version(version), m_name(name.empty() ? version.version : name) {
    m_dialog = gtk_dialog_new_with_buttons(
        I18n::fmt(I18n::tr("InstallProgressDialog", "Installing %1"), version.version).c_str(),
        parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("InstallProgressDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(m_dialog), 420, 160);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_dialog), "/install.png");

    m_cancelBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_CANCEL);

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(m_dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 8);

    GtkWidget *nameLbl = GtkUtil::makeLabel(
        I18n::fmt(I18n::tr("InstallProgressDialog", "Installing KoGaMa %1"), version.version));
    GtkUtil::addClass(nameLbl, "bold-label");
    m_progressBar = gtk_progress_bar_new();
    m_statusLabel = GtkUtil::makeLabel("", true);
    GtkUtil::addClass(m_statusLabel, "muted");

    gtk_box_pack_start(GTK_BOX(content), nameLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), m_progressBar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), m_statusLabel, FALSE, FALSE, 0);

    m_tempZip = Util::tempDir() + "/openkogama-" + (m_version.sha256.empty() ? Util::uuid128() : m_version.sha256) + ".zip";
}

InstallProgressDialog::~InstallProgressDialog() {
    m_alive.reset();
    Util::cancelTimer(m_closeTimer);
    if (m_http) m_http->cancel();
    if (m_assets) m_assets->cancel();
    if (m_dialog) gtk_widget_destroy(m_dialog);
}

void InstallProgressDialog::setProgress(int pct) {
    m_progress = std::max(m_progress, std::clamp(pct, 0, 100));
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m_progressBar), m_progress / 100.0);
}

void InstallProgressDialog::setStatus(const std::string &text) {
    gtk_label_set_text(GTK_LABEL(m_statusLabel), text.c_str());
}

void InstallProgressDialog::startNextUrl() {
    if (m_cancelled) return;
    if (m_urlIndex >= m_version.urls.size()) {
        setStatus(I18n::tr("InstallProgressDialog", "Could not download this version, all sources failed"));
        return;
    }

    std::string url = m_version.urls[m_urlIndex++];
    Util::Url parsed = Util::Url::parse(url);
    setStatus(I18n::fmt(I18n::tr("InstallProgressDialog", "Downloading from %1"), parsed.host));

    HttpRequest req;
    req.url = url;
    req.followRedirects = true;
    req.timeoutMs = 0;

    m_http = Http::downloadToFile(
        req, m_tempZip, !m_version.sha256.empty(), false,
        [this](int64_t done, int64_t total) {
            if (m_cancelled) return;
            int64_t denom = total > 0 ? total : m_version.zipSize;
            if (denom > 0) {
                int pct = static_cast<int>(std::clamp<int64_t>((done * 60) / denom, 0, 60));
                setProgress(pct);
            }
        },
        [this](Http::FileDownloadResult res) {
            m_http.reset();
            if (m_cancelled) return;
            if (!res.ok()) {
                unlink(m_tempZip.c_str());
                startNextUrl();
                return;
            }
            if (!m_version.sha256.empty() && Util::toLower(res.sha256Hex) != Util::toLower(m_version.sha256)) {
                unlink(m_tempZip.c_str());
                startNextUrl();
                return;
            }
            startExtraction();
        });
}

void InstallProgressDialog::startExtraction() {
    m_extracting = true;
    setProgress(62);
    setStatus(I18n::tr("InstallProgressDialog", "Extracting..."));
    gtk_widget_set_sensitive(m_cancelBtn, FALSE);

    Util::ensureDir(Paths::instances());
    std::string folderName = m_name;
    for (char &c : folderName) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            c = '-';
        }
    }
    folderName = Util::trim(folderName);
    if (folderName.empty()) folderName = m_version.version;
    std::string dest = Paths::instances() + "/" + folderName;
    int n = 2;
    while (Util::dirExists(dest) || Util::fileExists(dest)) {
        dest = Paths::instances() + "/" + folderName + " (" + std::to_string(n++) + ")";
    }

    std::string zipPath = m_tempZip;
    std::thread([this, zipPath, dest]() {
        ZipArchive zip;
        bool ok = zip.openFile(zipPath) && zip.extractAll(dest);
        unlink(zipPath.c_str());

        if (ok) {
            nlohmann::json meta = {
                {"name", m_name},
                {"version", m_version.version},
                {"unityVersion", m_version.unityVersion},
                {"il2cpp", m_version.il2cpp},
                {"sha256", m_version.sha256},
                {"id", m_version.id},
                {"installedAt", Util::currentIsoUtc()},
            };
            ok = Util::writeFileAtomic(dest + "/instance.json", meta.dump(2) + "\n");
        } else {
            Util::removeRecursive(dest);
        }

        Util::postToMain([this, ok, dest]() {
            m_extracting = false;
            gtk_widget_set_sensitive(m_cancelBtn, TRUE);
            if (!ok) {
                setStatus(I18n::tr("InstallProgressDialog", "Extraction failed"));
                return;
            }
            m_dest = dest;
            startAssets();
        });
    }).detach();
}

void InstallProgressDialog::startAssets() {
    setProgress(65);
    setStatus(I18n::tr("InstallProgressDialog", "Downloading game assets..."));

    std::string verKey = m_version.unityVersion.empty()
                             ? m_version.version
                             : (m_version.version + "@" + m_version.unityVersion);

    m_assets = std::make_shared<AssetInstaller>();
    m_assets->onProgress = [this](int64_t done, int64_t total) {
        if (total > 0) {
            int pct = 65 + static_cast<int>(std::clamp<int64_t>((done * 35) / total, 0, 35));
            setProgress(pct);
        }
    };
    m_assets->onFinished = [this](bool ok) {
        setProgress(100);
        if (ok) {
            setStatus(I18n::fmt(I18n::tr("InstallProgressDialog", "Installed to %1"), m_dest));
        } else {
            setStatus(I18n::tr("InstallProgressDialog", "Installed, some game assets will download on launch"));
        }
        m_accepted = true;
        m_closeTimer = Util::postAfterMs(ok ? 800 : 2500, [this]() {
            m_closeTimer = 0;
            if (m_dialog) gtk_dialog_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_ACCEPT);
        });
    };
    m_assets->start(verKey);
}

void InstallProgressDialog::handleCancel() {
    if (m_extracting) return;
    if (!m_dest.empty()) {
        if (m_assets) m_assets->cancel();
        m_accepted = true;
        gtk_dialog_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_ACCEPT);
        return;
    }
    m_cancelled = true;
    if (m_http) m_http->cancel();
    unlink(m_tempZip.c_str());
}

bool InstallProgressDialog::run() {
    gtk_widget_show_all(m_dialog);
    std::weak_ptr<bool> weak = m_alive;
    Util::postToMain([this, weak]() {
        if (!weak.expired()) startNextUrl();
    });

    for (;;) {
        gint resp = gtk_dialog_run(GTK_DIALOG(m_dialog));
        if (resp == GTK_RESPONSE_ACCEPT) return true;
        if (m_extracting) continue;
        handleCancel();
        return m_accepted;
    }
}
