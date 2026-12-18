#include "gameruntime.h"
#include "paths.h"
#include "settings.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sys/utsname.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

constexpr const char *ServerName = "openkogama-server";
constexpr const char *SystemWine = "wine";
constexpr int RegistryReadMs = 30000;
constexpr int RegistryWriteMs = 30000;
constexpr int PrefixInitMs = 120000;
constexpr const char *ProtonGeLatestApi =
    "https://api.github.com/repos/GloriousEggroll/proton-ge-custom/releases/latest";

bool isSystemWineMode() {
    return Util::envOr("OPENKOGAMA_PROTON").empty() && Settings::protonPath() == SystemWine;
}

std::string findInPath(const std::string &name) {
    if (name.find('/') != std::string::npos) {
        return Util::isExecutableFile(name) ? name : std::string{};
    }
    for (const auto &dir : Util::split(Util::envOr("PATH"), ':', true)) {
        std::string cand = dir + "/" + name;
        if (Util::isExecutableFile(cand)) return cand;
    }
    return {};
}

std::string wineBinary() {
    std::string env = Util::trim(Util::envOr("OPENKOGAMA_WINE"));
    if (!env.empty()) return findInPath(env);
    std::string w = findInPath("wine");
    if (!w.empty()) return w;
    return findInPath("wine64");
}

std::string winePrefix() {
    std::string env = Util::trim(Util::envOr("WINEPREFIX"));
    if (!env.empty()) return Util::cleanPath(env);
    return Util::cleanPath(Util::envOr("HOME", "/tmp") + "/.wine");
}

std::map<std::string, std::string> wineEnvironment(const std::map<std::string, std::string> &base) {
    auto env = base.empty() ? ChildProcess::currentEnvironment() : base;
    env["WINEPREFIX"] = winePrefix();
    if (env.find("WINEDEBUG") == env.end()) env["WINEDEBUG"] = "-all";
    return env;
}

std::string compatDataPath() {
    std::string env = Util::envOr("STEAM_COMPAT_DATA_PATH");
    return !env.empty() ? env : (Paths::data() + "/proton");
}

std::string prefixPath() {
    return isSystemWineMode() ? winePrefix() : (compatDataPath() + "/pfx");
}

std::string managedRuntimesDir() {
    return Paths::data() + "/proton/runtimes";
}

std::string steamClientInstallPath() {
    std::string env = Util::envOr("STEAM_COMPAT_CLIENT_INSTALL_PATH");
    return !env.empty() ? env : compatDataPath();
}

std::string resolveProtonScript(const std::string &candidate) {
    if (candidate.empty()) return {};
    if (Util::dirExists(candidate)) {
        std::string script = candidate + "/proton";
        if (Util::isExecutableFile(script)) return script;
        return {};
    }
    if (Util::isExecutableFile(candidate)) return candidate;
    return {};
}

bool isManagedProton(const std::string &scriptPath) {
    std::string dir = Util::cleanPath(managedRuntimesDir());
    std::string cleaned = Util::cleanPath(scriptPath);
    return Util::startsWith(cleaned, dir + "/");
}

Util::Version parseProtonVersion(const std::string &name) {
    static const std::regex re(R"(^GE-Proton(\d+)(?:[-.](\d+))?(?:[-.](\d+))?)", std::regex::icase);
    std::smatch m;
    Util::Version v;
    if (std::regex_search(name, m, re)) {
        for (size_t i = 1; i < m.size(); ++i) {
            if (m[i].matched) v.segments.push_back(std::stoi(m[i].str()));
        }
    }
    return v;
}

std::vector<GameRuntime::ProtonBuild> scanProtonDirs() {
    std::vector<GameRuntime::ProtonBuild> builds;
    std::string dir = managedRuntimesDir();
    if (!Util::dirExists(dir)) return builds;

    std::set<std::string> seenCanon;
    std::set<std::string> seenNames;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_directory()) continue;
        std::string name = entry.path().filename().string();
        if (!Util::startsWithI(name, "GE-Proton")) continue;
        std::string script = resolveProtonScript(entry.path().string());
        if (script.empty()) continue;
        auto canon = fs::weakly_canonical(script, ec).string();
        std::string lowerName = Util::toLower(name);
        if (seenCanon.count(canon) || seenNames.count(lowerName)) continue;
        seenCanon.insert(canon);
        seenNames.insert(lowerName);
        builds.push_back({name, script});
    }

    std::sort(builds.begin(), builds.end(), [](const auto &a, const auto &b) {
        auto va = parseProtonVersion(a.name);
        auto vb = parseProtonVersion(b.name);
        if (va.valid() && vb.valid() && va != vb) return va > vb;
        return a.name > b.name;
    });
    return builds;
}

std::map<std::string, std::string> protonEnvironment(const std::map<std::string, std::string> &base) {
    auto env = base.empty() ? ChildProcess::currentEnvironment() : base;
    std::string compat = compatDataPath();
    Util::ensureDir(compat);

    env["STEAM_COMPAT_DATA_PATH"] = compat;
    env["STEAM_COMPAT_CLIENT_INSTALL_PATH"] = steamClientInstallPath();
    if (env.find("STEAM_COMPAT_APP_ID") == env.end()) env["STEAM_COMPAT_APP_ID"] = "0";
    if (env.find("SteamAppId") == env.end()) env["SteamAppId"] = "0";
    if (env.find("WINEDEBUG") == env.end()) env["WINEDEBUG"] = "-all";

    auto appDirIt = env.find("APPDIR");
    if (appDirIt != env.end() && !appDirIt->second.empty()) {
        std::string appDir = appDirIt->second;
        auto ldIt = env.find("LD_LIBRARY_PATH");
        if (ldIt != env.end()) {
            std::vector<std::string> kept;
            for (const auto &p : Util::split(ldIt->second, ':', true)) {
                if (!Util::startsWith(p, appDir)) kept.push_back(p);
            }
            if (kept.empty()) env.erase(ldIt);
            else ldIt->second = Util::join(kept, ":");
        }
    }
    env.erase("PYTHONHOME");
    env.erase("PYTHONPATH");
    env.erase("QT_PLUGIN_PATH");
    return env;
}

void ensureProtonFonts() {
    std::string fontsDir = prefixPath() + "/drive_c/windows/Fonts";
    if (!Util::dirExists(fontsDir)) return;
    auto linkIfMissing = [&](const std::string &src, const std::string &dst) {
        std::string srcPath = fontsDir + "/" + src;
        std::string dstPath = fontsDir + "/" + dst;
        if (!Util::fileExists(dstPath) && Util::fileExists(srcPath)) {
            std::error_code ec;
            fs::create_symlink(src, dstPath, ec);
        }
    };
    linkIfMissing("arialbd.ttf", "segoeuib.ttf");
    linkIfMissing("arial.ttf", "segoeui.ttf");
}

bool ensurePrefixInitialized(const std::string &proton) {
    if (Util::fileExists(prefixPath() + "/system.reg")) return true;
    ChildProcess proc;
    proc.setProgram(proton);
    proc.setArguments({"run", "cmd", "/c", "exit", "0"});
    proc.setEnvironment(protonEnvironment({}));
    proc.setMergeChannels(true);
    auto res = proc.runSync(PrefixInitMs);
    return res.started && !res.timedOut && Util::fileExists(prefixPath() + "/system.reg");
}

bool runInPrefix(const std::vector<std::string> &args, int timeoutMs, std::string *output = nullptr) {
    if (isSystemWineMode()) {
        std::string wine = wineBinary();
        if (wine.empty()) return false;
        ChildProcess proc;
        proc.setProgram(wine);
        proc.setArguments(args);
        proc.setEnvironment(wineEnvironment({}));
        proc.setMergeChannels(true);
        auto res = proc.runSync(timeoutMs);
        if (output) *output = res.output;
        return res.started && !res.timedOut && res.exitCode == 0;
    }
    std::string proton = GameRuntime::activeProton();
    if (proton.empty()) return false;
    if (!ensurePrefixInitialized(proton)) return false;
    std::vector<std::string> full = {"runinprefix"};
    full.insert(full.end(), args.begin(), args.end());
    ChildProcess proc;
    proc.setProgram(proton);
    proc.setArguments(full);
    proc.setEnvironment(protonEnvironment({}));
    proc.setMergeChannels(true);
    auto res = proc.runSync(timeoutMs);
    if (output) *output = res.output;
    return res.started && !res.timedOut && res.exitCode == 0;
}

std::string cpuArch() {
    struct utsname uts{};
    if (uname(&uts) == 0) {
        std::string m = Util::toLower(uts.machine);
        if (m.find("arm") != std::string::npos || m.find("aarch64") != std::string::npos) {
            return "aarch64";
        }
    }
    return "x86_64";
}

} // namespace

namespace GameRuntime {

bool needsWine(const std::string &program) {
    std::ifstream f(program, std::ios::binary);
    if (f) {
        char magic[2] = {};
        if (f.read(magic, 2)) {
            return magic[0] == 'M' && magic[1] == 'Z';
        }
    }
    return Util::endsWithI(program, ".exe");
}

bool systemWineFound() {
    return !wineBinary().empty();
}

bool wineAvailable() {
    return isSystemWineMode() ? systemWineFound() : !activeProton().empty();
}

std::vector<ProtonBuild> installedProtons() {
    return scanProtonDirs();
}

std::string activeProton() {
    std::string env = Util::envOr("OPENKOGAMA_PROTON");
    if (!env.empty()) {
        std::string resolved = resolveProtonScript(env);
        if (!resolved.empty()) return resolved;
    }
    if (isSystemWineMode()) return {};
    std::string configured = Settings::protonPath();
    if (!configured.empty()) {
        std::string resolved = resolveProtonScript(configured);
        if (!resolved.empty() && isManagedProton(resolved)) return resolved;
    }
    auto builds = scanProtonDirs();
    if (!builds.empty()) return builds.front().path;
    return {};
}

std::string gameHome() {
    std::string env = Util::envOr("OPENKOGAMA_GAME_HOME");
    if (!env.empty()) return env;
    if (isSystemWineMode()) {
        std::string user = Util::envOr("USER");
        if (user.empty()) user = fs::path(Util::envOr("HOME", "/tmp")).filename().string();
        return Util::cleanPath(winePrefix() + "/drive_c/users/" + user);
    }
    return prefixPath() + "/drive_c/users/steamuser";
}

std::string gameTemp() {
    return gameHome() + "/Temp";
}

std::string windowsPath(const std::string &path) {
    std::string cleaned = Util::cleanPath(path);
    if (cleaned.empty()) return {};
    if (cleaned[0] != '/') {
        return Util::replaceAll(cleaned, "/", "\\");
    }
    std::string driveC = Util::cleanPath(prefixPath() + "/drive_c");
    if (cleaned == driveC) return "C:\\";
    if (Util::startsWith(cleaned, driveC + "/")) {
        std::string rel = cleaned.substr(driveC.size() + 1);
        return "C:\\" + Util::replaceAll(rel, "/", "\\");
    }
    return "Z:" + Util::replaceAll(cleaned, "/", "\\");
}

std::string serverExecutable() { return ServerName; }

std::string serverProgram() {
    return Paths::server() + "/" + serverExecutable();
}

bool hasServer() {
    return Util::fileExists(serverProgram());
}

bool isServerProgram(const std::string &program) {
    return fs::path(program).filename().string() == serverExecutable();
}

void prepare(ChildProcess *process) {
    if (!process) return;
    if (!needsWine(process->program())) return;
    if (isSystemWineMode()) {
        std::string wine = wineBinary();
        if (wine.empty()) return;
        std::string origProgram = process->program();
        std::vector<std::string> newArgs;
        newArgs.push_back(origProgram);
        for (const auto &a : process->arguments()) newArgs.push_back(a);
        process->setProgram(wine);
        process->setArguments(newArgs);
        process->setEnvironment(wineEnvironment(process->environment()));
        return;
    }
    std::string proton = activeProton();
    if (proton.empty()) return;

    ensureProtonFonts();
    std::string origProgram = process->program();
    std::vector<std::string> newArgs;
    newArgs.push_back("run");
    newArgs.push_back(origProgram);
    for (const auto &a : process->arguments()) newArgs.push_back(a);

    process->setProgram(proton);
    process->setArguments(newArgs);
    process->setEnvironment(protonEnvironment(process->environment()));
}

std::string registryValue(const std::string &key, const std::string &name) {
    std::string out;
    if (!runInPrefix({"reg", "query", key, "/v", name}, RegistryReadMs, &out)) return {};
    static const std::regex multiSpace(R"(\s{2,})");
    for (const auto &rawLine : Util::split(out, '\n', true)) {
        std::string line = Util::trim(rawLine);
        if (line.empty()) continue;
        std::sregex_token_iterator it(line.begin(), line.end(), multiSpace, -1);
        std::sregex_token_iterator end;
        std::vector<std::string> parts(it, end);
        if (parts.size() >= 3 && parts[0] == name) {
            std::vector<std::string> tail(parts.begin() + 2, parts.end());
            return Util::join(tail, "  ");
        }
    }
    return {};
}

bool setRegistryValue(const std::string &key, const std::string &name, const std::string &value) {
    return runInPrefix({"reg", "add", key, "/v", name, "/t", "REG_SZ", "/d", value, "/f"}, RegistryWriteMs);
}

bool ensureAvailable(GtkWindow *parent) {
    if (wineAvailable()) return true;
    if (GtkUtil::headlessTestMode()) return false;

    GtkWidget *dlg = gtk_message_dialog_new(
        parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
        "%s",
        I18n::tr("GameRuntime",
                 "KoGaMa runs on Linux through GE-Proton, a Wine build made for games.\n\n"
                 "Download and install the latest GE-Proton now? (~600 MB)").c_str());
    gtk_window_set_title(GTK_WINDOW(dlg), I18n::tr("GameRuntime", "GE-Proton").c_str());
    gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("GameRuntime", "Cancel").c_str(), GTK_RESPONSE_CANCEL);
    if (systemWineFound()) {
        gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("GameRuntime", "Use system Wine").c_str(), 1);
    }
    GtkWidget *dlBtn = gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("GameRuntime", "Download").c_str(), 2);
    GtkUtil::addClass(dlBtn, "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), 2);
    gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);

    if (resp == 1) {
        Settings::setProtonPath(SystemWine);
        return true;
    }
    if (resp == 2) {
        return installProton(parent);
    }
    return false;
}

bool installProton(GtkWindow *parent, std::string *installedPath) {
    if (GtkUtil::headlessTestMode()) return false;

    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("GameRuntime", "Install GE-Proton").c_str(),
        parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("GameRuntime", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 420, 150);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 8);

    GtkWidget *statusLbl = GtkUtil::makeLabel(I18n::tr("GameRuntime", "Checking latest GE-Proton release..."), true);
    GtkWidget *bar = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(content), statusLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), bar, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    bool cancelled = false;
    std::shared_ptr<HttpHandle> activeHandle;
    g_signal_connect(dlg, "response", G_CALLBACK(+[](GtkDialog *, gint, gpointer data) {
        *static_cast<bool *>(data) = true;
    }), &cancelled);

    auto pumpWhile = [&](std::atomic<bool> &done) {
        GMainContext *ctx = g_main_context_default();
        while (!done.load(std::memory_order_acquire)) {
            if (cancelled && activeHandle) activeHandle->cancel();
            g_main_context_iteration(ctx, TRUE);
        }
    };

    // 1. Fetch latest release metadata
    HttpRequest relReq;
    relReq.url = ProtonGeLatestApi;
    relReq.userAgent = "OpenKogamaLauncher/1.9.7";
    relReq.followRedirects = true;
    relReq.timeoutMs = 30000;

    std::atomic<bool> relDone{false};
    HttpResponse relRes;
    activeHandle = Http::async(relReq, [&](HttpResponse r) {
        relRes = std::move(r);
        relDone.store(true, std::memory_order_release);
    });
    pumpWhile(relDone);

    if (cancelled) {
        gtk_widget_destroy(dlg);
        return false;
    }
    if (!relRes.ok()) {
        gtk_widget_destroy(dlg);
        GtkUtil::warningBox(parent, I18n::tr("GameRuntime", "GE-Proton"),
                            I18n::tr("GameRuntime", "Could not check for GE-Proton releases."));
        return false;
    }

    auto relJson = nlohmann::json::parse(relRes.body, nullptr, false);
    std::string tag = relJson.is_object() ? JsonUtil::get(relJson, "tag_name", "") : "";
    auto existing = scanProtonDirs();
    auto latestVer = parseProtonVersion(tag);
    for (const auto &b : existing) {
        auto bVer = parseProtonVersion(b.name);
        if ((latestVer.valid() && bVer.valid() && bVer >= latestVer) || Util::startsWithI(b.name, tag)) {
            gtk_widget_destroy(dlg);
            if (installedPath) *installedPath = b.path;
            GtkUtil::infoBox(parent, I18n::tr("GameRuntime", "GE-Proton"),
                             I18n::fmt(I18n::tr("GameRuntime", "%1 is already installed."), b.name));
            return false;
        }
    }

    std::string arch = cpuArch();
    std::string tarUrl, tarName, shaUrl;
    int64_t expectedSize = 0;

    if (relJson.is_object() && relJson.contains("assets") && relJson["assets"].is_array()) {
        for (const auto &asset : relJson["assets"]) {
            std::string name = JsonUtil::get(asset, "name", "");
            std::string url = JsonUtil::get(asset, "browser_download_url", "");
            if (!Util::startsWithI(url, "https://")) continue;
            bool isArm = Util::containsI(name, "aarch64") || Util::containsI(name, "arm64");
            bool matchesArch = (arch == "aarch64") ? isArm : !isArm;
            if (Util::endsWithI(name, ".tar.gz") && matchesArch && tarUrl.empty()) {
                tarUrl = url;
                tarName = name;
                expectedSize = JsonUtil::get(asset, "size", int64_t{0});
            } else if (Util::endsWithI(name, ".sha512sum") && matchesArch && shaUrl.empty()) {
                shaUrl = url;
            }
        }
    }

    if (tarUrl.empty() || shaUrl.empty()) {
        gtk_widget_destroy(dlg);
        GtkUtil::warningBox(parent, I18n::tr("GameRuntime", "GE-Proton"),
                            I18n::tr("GameRuntime", "No compatible GE-Proton package was found."));
        return false;
    }

    std::string expectedSha512;
    {
        HttpRequest sReq;
        sReq.url = shaUrl;
        sReq.userAgent = "OpenKogamaLauncher/1.9.7";
        sReq.followRedirects = true;
        sReq.timeoutMs = 15000;
        std::atomic<bool> sDone{false};
        HttpResponse sRes;
        activeHandle = Http::async(sReq, [&](HttpResponse r) {
            sRes = std::move(r);
            sDone.store(true, std::memory_order_release);
        });
        pumpWhile(sDone);
        static const std::regex shaRe("^[0-9a-fA-F]{128}$");
        if (sRes.ok()) {
            auto toks = Util::splitWhitespace(sRes.body);
            if (!toks.empty() && std::regex_match(toks[0], shaRe)) {
                expectedSha512 = Util::toLower(toks[0]);
            }
        }
    }

    if (cancelled) {
        gtk_widget_destroy(dlg);
        return false;
    }
    if (expectedSha512.empty()) {
        gtk_widget_destroy(dlg);
        GtkUtil::warningBox(parent, I18n::tr("GameRuntime", "GE-Proton"),
                            I18n::fmt(I18n::tr("GameRuntime", "Could not get the checksum of %1. Please try again."), tag));
        return false;
    }

    std::string runtimes = managedRuntimesDir();
    Util::ensureDir(runtimes);
    std::string archivePath = runtimes + "/.download-" + tarName;

    gtk_label_set_text(GTK_LABEL(statusLbl),
                       I18n::fmt(I18n::tr("GameRuntime", "Downloading %1..."), tag).c_str());

    HttpRequest dlReq;
    dlReq.url = tarUrl;
    dlReq.userAgent = "OpenKogamaLauncher/1.9.7";
    dlReq.followRedirects = true;
    dlReq.timeoutMs = 0;

    std::atomic<bool> dlDone{false};
    Http::FileDownloadResult dlRes;
    activeHandle = Http::downloadToFile(
        dlReq, archivePath, false, !expectedSha512.empty(),
        [&](int64_t done, int64_t total) {
            int64_t denom = total > 0 ? total : expectedSize;
            if (denom > 0) {
                double frac = std::clamp(static_cast<double>(done) / denom, 0.0, 1.0);
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), frac * 0.85);
            }
        },
        [&](Http::FileDownloadResult r) {
            dlRes = std::move(r);
            dlDone.store(true, std::memory_order_release);
        });
    pumpWhile(dlDone);

    if (cancelled || !dlRes.ok() ||
        (!expectedSha512.empty() && Util::toLower(dlRes.sha512Hex) != expectedSha512)) {
        unlink(archivePath.c_str());
        gtk_widget_destroy(dlg);
        if (!cancelled) {
            GtkUtil::warningBox(parent, I18n::tr("GameRuntime", "GE-Proton"),
                                I18n::tr("GameRuntime", "Failed to download or verify GE-Proton."));
        }
        return false;
    }

    // Extract with tar -xzf
    gtk_label_set_text(GTK_LABEL(statusLbl), I18n::tr("GameRuntime", "Extracting GE-Proton...").c_str());
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), 0.9);
    GtkWidget *cancelBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_CANCEL);
    if (cancelBtn) gtk_widget_set_sensitive(cancelBtn, FALSE);
    GtkUtil::processEvents();

    std::string extractTmp = runtimes + "/.extract-tmp";
    Util::removeRecursive(extractTmp);
    Util::ensureDir(extractTmp);

    std::atomic<bool> tarDone{false};
    bool tarOk = false;
    std::thread([&]() {
        ChildProcess tar;
        tar.setProgram("tar");
        tar.setArguments({"-xzf", archivePath, "-C", extractTmp});
        auto r = tar.runSync(300000);
        tarOk = r.started && !r.timedOut && r.exitCode == 0;
        tarDone.store(true, std::memory_order_release);
        g_main_context_wakeup(nullptr);
    }).detach();
    while (!tarDone.load(std::memory_order_acquire)) {
        g_main_context_iteration(g_main_context_default(), TRUE);
    }
    unlink(archivePath.c_str());

    std::string foundDir;
    std::string foundName;
    if (tarOk) {
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator(extractTmp, ec)) {
            if (entry.is_directory() && !resolveProtonScript(entry.path().string()).empty()) {
                foundDir = entry.path().string();
                foundName = entry.path().filename().string();
                break;
            }
        }
    }

    if (foundDir.empty()) {
        Util::removeRecursive(extractTmp);
        gtk_widget_destroy(dlg);
        GtkUtil::warningBox(parent, I18n::tr("GameRuntime", "GE-Proton"),
                            I18n::tr("GameRuntime", "Could not extract GE-Proton."));
        return false;
    }

    std::string destDir = runtimes + "/" + foundName;
    Util::removeRecursive(destDir);
    std::error_code ec;
    fs::rename(foundDir, destDir, ec);
    Util::removeRecursive(extractTmp);
    gtk_widget_destroy(dlg);

    if (ec) {
        GtkUtil::warningBox(parent, I18n::tr("GameRuntime", "GE-Proton"),
                            I18n::tr("GameRuntime", "Could not finalize GE-Proton installation."));
        return false;
    }

    std::string script = resolveProtonScript(destDir);
    Settings::setProtonPath(script);
    if (installedPath) *installedPath = script;
    return !script.empty();
}

} // namespace GameRuntime
