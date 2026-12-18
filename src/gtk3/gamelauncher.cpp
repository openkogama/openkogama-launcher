#include "gamelauncher.h"
#include "account.h"
#include "clientpatches.h"
#include "consolewindow.h"
#include "discordpresence.h"
#include "gameruntime.h"
#include "languages.h"
#include "paths.h"
#include "playerprofile.h"
#include "serverfeatures.h"
#include "settings.h"
#include "webplayerruntime.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <unistd.h>

namespace {

constexpr int NameTimeoutMs = 3000;
constexpr int ServerTimeoutMs = 5000;
constexpr int TunnelTimeoutMs = 10000;
constexpr int PluginsPollMs = 250;
constexpr int MaxNickname = 20;
constexpr int64_t PendingLifeMs = 10LL * 60LL * 1000LL;

std::function<void()> g_pendingJoin;
int64_t g_pendingSinceMs = 0;

bool nameClaimed(const std::string &server, const std::string &nickname) {
    if (nickname.empty()) return false;
    HttpRequest req;
    req.url = server + "/api/name?name=" + Util::urlEncode(nickname);
    req.timeoutMs = NameTimeoutMs;
    req.followRedirects = false;
    HttpResponse res = Http::syncUi(req);
    if (!res.ok()) return false;
    auto j = nlohmann::json::parse(res.body, nullptr, false);
    return j.is_object() && JsonUtil::get(j, "claimed", false);
}

std::string preferredAddress(const std::string &current, const std::string &advertised) {
    if (advertised.empty()) return current;
    Util::Url cur = Util::Url::parse(current);
    Util::Url adv = Util::Url::parse(advertised);
    if (!adv.valid || (adv.scheme != "http" && adv.scheme != "https") || adv.host.empty()) return current;
    if (cur.scheme == "https" && adv.scheme == "http") return current;
    if (adv.isLoopbackHost()) return current;
    adv.path.clear();
    return adv.toString(false);
}

bool waitForPlugins(GtkWindow *parent, const std::string &url) {
    if (!ServerFeatures::starting(url, ServerTimeoutMs)) return true;
    if (GtkUtil::headlessTestMode()) return true;

    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("GameLauncher", "Starting plugins").c_str(), parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("GameLauncher", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 340, 110);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 8);
    GtkWidget *lbl = GtkUtil::makeLabel(I18n::tr("GameLauncher", "Waiting for server plugins to finish loading..."), true);
    GtkWidget *bar = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(content), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), bar, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    bool cancelled = false;
    g_signal_connect(dlg, "response", G_CALLBACK(+[](GtkDialog *, gint, gpointer data) {
        *static_cast<bool *>(data) = true;
    }), &cancelled);

    while (!cancelled && ServerFeatures::starting(url, ServerTimeoutMs)) {
        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(bar));
        int64_t until = Util::nowMs() + PluginsPollMs;
        while (!cancelled && Util::nowMs() < until) {
            GtkUtil::processEvents();
            usleep(15000);
        }
    }
    gtk_widget_destroy(dlg);
    return !cancelled;
}

bool acceptRules(GtkWindow *parent, const std::string &key, const std::vector<std::string> &rules) {
    if (rules.empty() || Settings::rulesSeen(key, rules)) return true;
    std::string body = I18n::tr("GameLauncher", "This server has rules you need to agree to before joining:") + "\n\n";
    for (const auto &r : rules) body += "• " + r + "\n";
    if (!GtkUtil::questionBox(parent, I18n::tr("GameLauncher", "Server rules"), body,
                              I18n::tr("GameLauncher", "Agree and join"),
                              I18n::tr("GameLauncher", "Cancel"), true)) {
        return false;
    }
    Settings::setRulesSeen(key, rules);
    return true;
}

std::string presenceDetails(const std::string &url, const std::string &mode) {
    if (url != LocalServerUrl) return "Playing on a server";
    if (mode == "edit") return "Building a world";
    if (mode == "avatar") return "Editing an avatar";
    return "Playing a world";
}

} // namespace

namespace GameLauncher {

bool resumeJoin() {
    if (!g_pendingJoin) return false;
    auto fn = std::move(g_pendingJoin);
    g_pendingJoin = nullptr;
    if (Util::nowMs() - g_pendingSinceMs > PendingLifeMs) return false;
    Util::postToMain(std::move(fn));
    return true;
}

std::shared_ptr<ChildProcess> start(
    const std::string &path,
    const std::string &exe,
    const std::string &url,
    const std::string &mode,
    int world,
    GtkWindow *parent,
    const std::string &code,
    const std::function<void()> &retry) {

    const bool local = (url == LocalServerUrl);
    const bool viaCode = !code.empty();

    if (local && !waitForPlugins(parent, url)) return nullptr;

    auto features = ServerFeatures::fetch(url, viaCode ? TunnelTimeoutMs : ServerTimeoutMs);
    std::string server = url;
    std::vector<std::string> notes;

    if (!local && features) {
        auto rules = ServerFeatures::rules(url, ServerTimeoutMs);
        if (!acceptRules(parent, viaCode ? code : url, rules)) return nullptr;
    }

    if (!local && !viaCode) {
        std::string pref = preferredAddress(url, ServerFeatures::address(url));
        if (pref != url) {
            notes.push_back("server redirected to " + pref);
            server = pref;
        }
    }

    const bool accounts = !local && (features ? ServerFeatures::allows(features, "accounts") : !viaCode);
    const bool required = features && std::find(features->begin(), features->end(), "accounts-required") != features->end();
    const std::string signedInName = Account::name();
    const bool signedIn = !signedInName.empty();
    const std::string nickname = Settings::nickname();

    if (accounts && !signedIn && features) {
        if (required) {
            if (GtkUtil::questionBox(
                    parent, I18n::tr("GameLauncher", "Account required"),
                    I18n::tr("GameLauncher", "This server requires an OpenKogama account. Sign in with your browser now?"),
                    I18n::tr("GameLauncher", "Sign in..."), I18n::tr("GameLauncher", "Cancel"), true)) {
                g_pendingJoin = retry;
                g_pendingSinceMs = Util::nowMs();
                Util::openExternalUrl(Account::signInPage());
            }
            return nullptr;
        }
        if (nameClaimed(server, nickname)) {
            if (GtkUtil::headlessTestMode()) return nullptr;
            GtkWidget *dlg = gtk_message_dialog_new(
                parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                "%s",
                I18n::fmt(I18n::tr("GameLauncher",
                                   "The nickname \"%1\" belongs to an OpenKogama account. Sign in to use it, or pick another nickname."),
                          nickname).c_str());
            gtk_window_set_title(GTK_WINDOW(dlg), I18n::tr("GameLauncher", "Nickname taken").c_str());
            gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("GameLauncher", "Cancel").c_str(), GTK_RESPONSE_CANCEL);
            gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("GameLauncher", "Change nickname").c_str(), 1);
            GtkWidget *siBtn = gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("GameLauncher", "Sign in...").c_str(), 2);
            GtkUtil::addClass(siBtn, "primary");
            gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
            gtk_widget_destroy(dlg);
            if (resp == 2) {
                g_pendingJoin = retry;
                g_pendingSinceMs = Util::nowMs();
                Util::openExternalUrl(Account::signInPage());
            } else if (resp == 1) {
                auto newName = GtkUtil::inputBox(parent, I18n::tr("GameLauncher", "Nickname"),
                                                 I18n::tr("GameLauncher", "Choose another nickname:"),
                                                 nickname, "", MaxNickname);
                if (newName && !Util::trim(*newName).empty()) {
                    Settings::setNickname(Util::trim(*newName));
                    if (retry) Util::postToMain(retry);
                }
            }
            return nullptr;
        }
    }

    // Read instance.json
    bool metaOk = false;
    auto meta = nlohmann::json::parse(Util::readFile(path + "/instance.json", &metaOk), nullptr, false);
    std::string version = meta.is_object() ? JsonUtil::get(meta, "version", "") : "";
    std::string unityVersion = meta.is_object() ? JsonUtil::get(meta, "unityVersion", "") : "";
    std::string instName = meta.is_object() ? JsonUtil::get(meta, "name", "") : "";
    std::string title = "KoGaMa " + (instName.empty() ? version : instName);

    std::string logsDir = path + "/logs";
    Util::ensureDir(logsDir);
    std::string logPath = logsDir + "/client-" + Util::currentTimestampCompact() + ".log";
    std::string gameLog = GameRuntime::windowsPath(logPath);

    std::string settingsKey = Util::uuid128();
    std::string session = server + "/session?mode=" + Util::urlEncode(mode);
    if (world > 0) session += "&world=" + std::to_string(world);
    if (!nickname.empty()) session += "&name=" + Util::urlEncode(nickname);
    if (viaCode) session += "&local=" + std::to_string(LocalHttpPort);
    session += "&key=" + settingsKey;
    std::string lang = Languages::current();
    if (!lang.empty()) session += "&language=" + Util::urlEncode(lang);

    bool isWeb = WebPlayerRuntime::isWebPlayerFile(exe);
    bool isUnity34 = isWeb && Util::startsWith(unityVersion, "3.4");
    std::string program;
    std::vector<std::string> args;

    if (isWeb) {
        if (isUnity34 && mode == "avatar") {
            GtkUtil::infoBox(parent, title, I18n::tr("GameLauncher", "This version has no avatar editor."));
            return nullptr;
        }
        if ((local || viaCode) && !WebPlayerRuntime::ensurePolicyPort(parent)) {
            return nullptr;
        }
        std::string webFile = path + "/" + exe;
        auto patchNotes = ClientPatches::applyWeb(webFile);
        notes.insert(notes.end(), patchNotes.begin(), patchNotes.end());
        program = Paths::player();
    } else {
        program = path + "/" + exe;
        if (!version.empty()) session += "&client=" + Util::urlEncode(version);
        if (!unityVersion.empty()) session += "&unity=" + Util::urlEncode(unityVersion);
        std::vector<std::string> activePatches;
        std::string themesVer;
        auto patchNotes = ClientPatches::apply(path, server, version, features, &activePatches, &themesVer, viaCode);
        notes.insert(notes.end(), patchNotes.begin(), patchNotes.end());
        if (!activePatches.empty()) {
            session += "&patches=" + Util::urlEncode(Util::join(activePatches, ","));
        }
        if (!themesVer.empty()) {
            session += "&themes=" + Util::urlEncode(themesVer);
        }
    }

    auto console = std::make_shared<ConsoleWindow>("Console - " + title);
    console->follow("Game", logPath);
    for (const auto &n : notes) console->note(n);
    if (isWeb) {
        console->followNewest("Unity", GameRuntime::gameTemp() + "/UnityWebPlayer/log", false);
    }
    if (local) {
        console->followNewest("Server", Paths::serverData() + "/logs", true);
    }
    console->onCrashed = [console]() {
        if (Settings::consoleOnCrash()) console->show();
    };

    std::string profNote = PlayerProfile::send(server, settingsKey, !local, features);
    if (!profNote.empty()) console->note(profNote);

    if (accounts && signedIn) {
        auto tick = Account::ticket(viaCode ? ("p2p:" + code) : server);
        if (tick.ok() && tick.body.contains("ticket") && tick.body["ticket"].is_string()) {
            session += "&ticket=" + Util::urlEncode(tick.body["ticket"].get<std::string>());
            console->note("signed in as " + signedInName);
        } else {
            if (required || (features && nameClaimed(server, nickname))) {
                GtkUtil::warningBox(parent, I18n::tr("GameLauncher", "Sign in"), tick.error());
                return nullptr;
            }
            console->note("joining as guest (" + tick.error() + ")");
        }
    }

    if (isWeb) {
        std::string winFile = GameRuntime::windowsPath(path + "/" + exe);
        if (isUnity34) {
            std::string uname = (viaCode && !nickname.empty()) ? Util::urlEncode(nickname) : "1";
            args = {
                winFile + "?Username=" + uname + "&Password=&PlanetName=" + std::to_string(world) +
                    "&EditMode=" + (mode == "play" ? "false" : "true"),
                "--serve-as", server + "/kogama2012/WebPlayer.unity3d",
                "--title", title,
                "--log", gameLog,
            };
        } else {
            args = {
                winFile,
                "--version", version,
                "--reply", "sendPlayerParams=" + session + "&client=" + version,
                "--title", title,
                "--log", gameLog,
            };
        }
    } else {
        args = {
            "kogamaPackage:" + Util::base64Encode(session),
            "-logFile", gameLog,
        };
    }

    if (GameRuntime::needsWine(program) && !GameRuntime::ensureAvailable(parent)) {
        return nullptr;
    }

    auto client = std::make_shared<ChildProcess>();
    client->setProgram(program);
    client->setArguments(args);
    client->setWorkingDirectory(path);
    GameRuntime::prepare(client.get());

    client->onFinished = [console, server, settingsKey, local](int exitCode, bool crashed) {
        console->gameFinished(exitCode, crashed);
        PlayerProfile::keep(server, settingsKey, local);
    };

    if (!client->start()) {
        GtkUtil::warningBox(parent, title,
                            I18n::fmt(I18n::tr("GameLauncher", "Could not start %1."), program));
        return nullptr;
    }

    DiscordPresence::show(client, presenceDetails(url, mode), title);
    if (Settings::consoleOnLaunch()) console->show();

    return client;
}

} // namespace GameLauncher
