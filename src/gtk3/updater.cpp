#include "updater.h"
#include "gameruntime.h"
#include "paths.h"
#include "core/gtkutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/process.h"
#include "core/util.h"

#ifdef HAVE_VELOPACK
#include "Velopack.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <thread>
#include <unistd.h>

namespace {

constexpr const char *Repository = "https://github.com/openkogama/openkogama-launcher";
constexpr int ShutdownMs = 2000;
constexpr int SaveMs = 4000;
constexpr int KillMs = 3000;

bool g_busy = false;

void stopChildren() {
    HttpRequest req;
    req.method = "GET";
    req.url = LocalServerUrl + "/shutdown";
    req.timeoutMs = ShutdownMs;
    req.followRedirects = false;
    Http::sync(req);

    auto procs = ChildProcess::activeProcesses();
    int64_t deadline = Util::nowMs() + SaveMs;
    for (const auto &p : procs) {
        if (!p->isRunning()) continue;
        if (!GameRuntime::isServerProgram(p->program())) continue;
        const auto &args = p->arguments();
        if (!args.empty() && (args[0] == "tunnel" || args[0] == "install")) continue;
        int rem = static_cast<int>(std::max<int64_t>(0, deadline - Util::nowMs()));
        if (rem > 0) p->waitForFinished(rem);
    }
    for (const auto &p : procs) {
        if (p->isRunning()) {
            p->kill();
            p->waitForFinished(KillMs);
        }
    }
}

} // namespace

namespace Updater {

void startup() {
#ifdef HAVE_VELOPACK
    try {
        Velopack::VelopackApp::Build().Run();
    } catch (...) {
    }
#endif
}

std::string version() {
#ifdef HAVE_VELOPACK
    try {
        auto mgr = std::make_shared<Velopack::UpdateManager>(
            std::make_unique<Velopack::GithubSource>(Repository, "", false));
        return mgr->GetCurrentVersion();
    } catch (...) {
        return {};
    }
#else
    return {};
#endif
}

void check(GtkWindow *window, GtkWidget *menuItem, bool asked) {
    if (g_busy) return;
    g_busy = true;

    std::string origLabel = menuItem ? gtk_menu_item_get_label(GTK_MENU_ITEM(menuItem)) : "";
    if (menuItem) {
        gtk_widget_set_sensitive(menuItem, FALSE);
        gtk_menu_item_set_label(GTK_MENU_ITEM(menuItem),
                                I18n::tr("Updater", "Checking for updates...").c_str());
    }

#ifdef HAVE_VELOPACK
    struct ProgressCtx {
        GtkWidget *menuItem;
        std::string targetVer;
        int lastPct = -1;
    };

    std::thread([window, menuItem, asked, origLabel]() {
        std::shared_ptr<Velopack::UpdateManager> mgr;
        std::optional<Velopack::UpdateInfo> info;
        std::string currentVer;
        std::string errMsg;

        try {
            mgr = std::make_shared<Velopack::UpdateManager>(
                std::make_unique<Velopack::GithubSource>(Repository, "", false));
            currentVer = mgr->GetCurrentVersion();
            if (currentVer.find('-') != std::string::npos) {
                mgr = std::make_shared<Velopack::UpdateManager>(
                    std::make_unique<Velopack::GithubSource>(Repository, "", true));
            }
            info = mgr->CheckForUpdates();
            if (info) {
                ProgressCtx pctx{menuItem, info->TargetFullRelease.Version, -1};
                mgr->DownloadUpdates(*info, [](void *ud, size_t pct) {
                    auto *ctx = static_cast<ProgressCtx *>(ud);
                    int p = static_cast<int>(pct);
                    if (p == ctx->lastPct) return;
                    ctx->lastPct = p;
                    GtkWidget *mi = ctx->menuItem;
                    std::string ver = ctx->targetVer;
                    Util::postToMain([mi, ver, p]() {
                        if (mi) {
                            std::string lbl = I18n::fmt(
                                I18n::tr("Updater", "Downloading %1... %2%"),
                                ver, std::to_string(p));
                            gtk_menu_item_set_label(GTK_MENU_ITEM(mi), lbl.c_str());
                        }
                    });
                }, &pctx);
            }
        } catch (const std::exception &ex) {
            errMsg = ex.what();
        } catch (...) {
            errMsg = "Unknown error";
        }

        Util::postToMain([window, menuItem, asked, origLabel, mgr, info, currentVer, errMsg]() {
            g_busy = false;
            if (menuItem) {
                gtk_menu_item_set_label(GTK_MENU_ITEM(menuItem), origLabel.c_str());
                gtk_widget_set_sensitive(menuItem, TRUE);
            }
            if (!info) {
                if (!asked) return;
                if (errMsg.empty()) {
                    GtkUtil::infoBox(
                        window, I18n::tr("Updater", "Updates"),
                        I18n::fmt(I18n::tr("Updater", "You have the newest version (%1)."),
                                  currentVer.empty() ? "dev" : currentVer));
                } else {
                    GtkUtil::warningBox(
                        window, I18n::tr("Updater", "Updates"),
                        I18n::fmt(I18n::tr("Updater", "Could not check for updates: %1"), errMsg));
                }
                return;
            }
            std::string newVer = info->TargetFullRelease.Version;
            if (GtkUtil::questionBox(
                    window, I18n::tr("Updater", "Update ready"),
                    I18n::fmt(I18n::tr("Updater", "OpenKogama %1 is ready. Restart now to update?"), newVer),
                    I18n::tr("Updater", "Restart"), I18n::tr("Updater", "Later"), true)) {
                stopChildren();
                try {
                    mgr->WaitExitThenApplyUpdates(*info);
                } catch (...) {
                }
                gtk_main_quit();
            }
        });
    }).detach();
#else
    Util::postToMain([window, menuItem, asked, origLabel]() {
        g_busy = false;
        if (menuItem) {
            gtk_menu_item_set_label(GTK_MENU_ITEM(menuItem), origLabel.c_str());
            gtk_widget_set_sensitive(menuItem, TRUE);
        }
        if (asked) {
            GtkUtil::infoBox(window, I18n::tr("Updater", "Updates"),
                             I18n::fmt(I18n::tr("Updater", "You have the newest version (%1)."), "dev"));
        }
    });
#endif
}

} // namespace Updater
