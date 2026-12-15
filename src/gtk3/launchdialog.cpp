#include "launchdialog.h"
#include "gameruntime.h"
#include "paths.h"
#include "core/gtkutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <regex>

namespace fs = std::filesystem;

namespace {

constexpr int DefaultHttpPort = 8080;
constexpr int DefaultPhotonPort = 5055;
constexpr int PortBusyExitCode = 3;
constexpr int MaxPollAttempts = 200;

std::string newestServerLog() {
    std::string dir = Paths::serverData() + "/logs";
    std::string best;
    int64_t bestTime = -1;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().string();
        if (!Util::startsWith(name, "server-") || !Util::endsWith(name, ".log")) continue;
        int64_t mt = Util::fileMtimeSec(entry.path().string());
        if (mt > bestTime) {
            bestTime = mt;
            best = entry.path().string();
        }
    }
    return best;
}

std::string lastErrorFromLog() {
    std::string log = newestServerLog();
    if (log.empty()) return {};
    bool ok = false;
    std::string content = Util::readFile(log, &ok);
    if (!ok) return {};
    auto lines = Util::split(content, '\n', true);
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        if (Util::containsI(*it, " error ")) {
            return Util::trim(*it);
        }
    }
    return {};
}

int parseBusyPortFromLog() {
    std::string log = newestServerLog();
    if (log.empty()) return 0;
    bool ok = false;
    std::string content = Util::readFile(log, &ok);
    if (!ok) return 0;
    static const std::regex re(R"(port\s+(\d+))", std::regex::icase);
    std::smatch m;
    if (std::regex_search(content, m, re)) {
        return std::atoi(m[1].str().c_str());
    }
    return 0;
}

} // namespace

void LaunchDialog::stopServer(const std::shared_ptr<ChildProcess> &server) {
    if (!server || !server->isRunning()) return;
    HttpRequest req;
    req.url = LocalServerUrl + "/shutdown";
    req.timeoutMs = 1500;
    req.followRedirects = false;
    Http::async(std::move(req), [server](HttpResponse) {
        if (server && server->isRunning()) {
            Util::postAfterMs(5000, [server]() {
                if (server->isRunning()) server->kill();
            });
        }
    });
}

LaunchDialog::LaunchDialog(GtkWindow *parent, const std::string &version)
    : m_version(version) {
    m_dialog = gtk_dialog_new_with_buttons(
        I18n::tr("LaunchDialog", "Starting server").c_str(), parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("LaunchDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(m_dialog), 420, 160);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_dialog), "/launch.png");

    m_cancelBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_CANCEL);

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(m_dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 8);

    GtkWidget *nameLbl = GtkUtil::makeLabel(I18n::tr("LaunchDialog", "Starting OpenKogama server"));
    GtkUtil::addClass(nameLbl, "bold-label");
    m_progressBar = gtk_progress_bar_new();
    m_statusLabel = GtkUtil::makeLabel(I18n::tr("LaunchDialog", "Checking game assets..."), true);
    GtkUtil::addClass(m_statusLabel, "muted");

    gtk_box_pack_start(GTK_BOX(content), nameLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), m_progressBar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), m_statusLabel, FALSE, FALSE, 0);
}

LaunchDialog::~LaunchDialog() {
    m_alive.reset();
    Util::cancelTimer(m_pollTimer);
    if (m_assets) m_assets->cancel();
    if (m_dialog) gtk_widget_destroy(m_dialog);
}

void LaunchDialog::setProgress(int pct) {
    m_progress = std::max(m_progress, std::clamp(pct, 0, 100));
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m_progressBar), m_progress / 100.0);
}

void LaunchDialog::setStatus(const std::string &text) {
    gtk_label_set_text(GTK_LABEL(m_statusLabel), text.c_str());
}

void LaunchDialog::fail(const std::string &message) {
    m_failed = true;
    Util::cancelTimer(m_pollTimer);
    m_progress = 0;
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(m_progressBar), 0.0);
    setStatus(message);
    if (m_cancelBtn) gtk_button_set_label(GTK_BUTTON(m_cancelBtn), I18n::tr("LaunchDialog", "Close").c_str());
}

void LaunchDialog::checkExistingServer() {
    if (m_cancelled) return;
    setProgress(50);
    setStatus(I18n::tr("LaunchDialog", "Checking server..."));

    HttpRequest req;
    req.url = LocalServerUrl + "/api/server";
    req.timeoutMs = 150;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired() || m_cancelled) return;
        if (res.ok()) {
            auto j = nlohmann::json::parse(res.body, nullptr, false);
            if (j.is_object() && j.contains("title")) {
                m_accepted = true;
                gtk_dialog_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_ACCEPT);
                return;
            }
        }
        startLocalServer();
    });
}

void LaunchDialog::startLocalServer(int excludePort) {
    if (m_cancelled) return;
    if (!GameRuntime::hasServer()) {
        fail(I18n::fmt(I18n::tr("LaunchDialog", "Server not found in %1"), Paths::server()));
        return;
    }

    setProgress(55);
    setStatus(I18n::tr("LaunchDialog", "Waiting for server..."));

    int httpPort = (excludePort == DefaultHttpPort) ? Util::pickFreePort(0, false)
                                                    : Util::pickFreePort(DefaultHttpPort, false);
    int photonPort = (excludePort == DefaultPhotonPort) ? Util::pickFreePort(0, true)
                                                        : Util::pickFreePort(DefaultPhotonPort, true);
    if (photonPort == httpPort) photonPort = Util::pickFreePort(0, true);

    LocalHttpPort = httpPort;
    LocalPhotonPort = photonPort;
    LocalServerUrl = "http://127.0.0.1:" + std::to_string(httpPort);

    Util::ensureDir(Paths::serverData());
    m_server = std::make_shared<ChildProcess>();
    m_server->setProgram(GameRuntime::serverProgram());
    std::vector<std::string> args = {"--http", std::to_string(httpPort), "--photon", std::to_string(photonPort)};
    if (m_offline) args.push_back("--offline");
    m_server->setArguments(args);
    m_server->setWorkingDirectory(Paths::serverData());
    GameRuntime::prepare(m_server.get());

    m_server->onFinished = [this](int exitCode, bool) {
        if (m_accepted || m_cancelled || m_failed) return;
        Util::cancelTimer(m_pollTimer);
        if (exitCode == PortBusyExitCode && !m_retried) {
            m_retried = true;
            int busy = parseBusyPortFromLog();
            startLocalServer(busy > 0 ? busy : LocalHttpPort);
            return;
        }
        std::string reason = lastErrorFromLog();
        if (reason.empty()) {
            fail(I18n::tr("LaunchDialog", "Server did not start"));
        } else {
            fail(I18n::fmt(I18n::tr("LaunchDialog", "Server did not start: %1"), reason));
        }
    };

    if (!m_server->start()) {
        fail(I18n::tr("LaunchDialog", "Server did not start"));
        return;
    }

    m_pollAttempts = 0;
    pollReady();
}

void LaunchDialog::pollReady() {
    if (m_cancelled || m_failed || m_accepted) return;
    if (++m_pollAttempts > MaxPollAttempts) {
        if (m_server) m_server->kill();
        fail(I18n::tr("LaunchDialog", "Server did not start"));
        return;
    }
    setProgress(60 + std::min(30, m_pollAttempts * 30 / MaxPollAttempts));

    HttpRequest req;
    req.url = LocalServerUrl + "/ping";
    req.timeoutMs = 150;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired() || m_cancelled || m_failed || m_accepted) return;
        if (res.ok()) {
            m_accepted = true;
            setProgress(100);
            gtk_dialog_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_ACCEPT);
            return;
        }
        m_pollTimer = Util::postAfterMs(50, [this, weak]() {
            if (weak.expired()) return;
            m_pollTimer = 0;
            pollReady();
        });
    });
}

bool LaunchDialog::run() {
    gtk_widget_show_all(m_dialog);

    std::weak_ptr<bool> weak = m_alive;
    Util::postToMain([this, weak]() {
        if (weak.expired()) return;
        m_assets = std::make_shared<AssetInstaller>();
        m_assets->onProgress = [this, weak](int64_t done, int64_t total) {
            if (!weak.expired() && total > 0) setProgress(static_cast<int>((done * 50) / total));
        };
        m_assets->onFinished = [this, weak](bool ok) {
            if (weak.expired()) return;
            m_offline = !ok;
            checkExistingServer();
        };
        m_assets->start(m_version);
    });

    gint resp = gtk_dialog_run(GTK_DIALOG(m_dialog));
    if (resp == GTK_RESPONSE_ACCEPT && m_accepted) {
        // Detach onFinished so server outlives dialog cleanly
        if (m_server) m_server->onFinished = nullptr;
        return true;
    }
    m_cancelled = true;
    Util::cancelTimer(m_pollTimer);
    if (m_assets) m_assets->cancel();
    stopServer(m_server);
    m_server.reset();
    return false;
}
