#include "links.h"
#include "settings.h"
#include "core/process.h"
#include "core/resources.h"
#include "core/util.h"

#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib-unix.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr size_t LinkLimit = 16384;
constexpr size_t TokenLimit = 512;
constexpr int ConnectTimeoutMs = 500;
constexpr int WriteTimeoutMs = 1000;
constexpr const char *DesktopFileName = "openkogama-launcher.desktop";
constexpr const char *SchemeMimeType = "x-scheme-handler/openkogama";

int g_listenFd = -1;
unsigned int g_listenWatch = 0;
std::string g_socketPath;
std::string g_startupToken;
std::function<void(const std::string &)> g_onOpen;

std::string primarySocketPath() {
    // Prefer XDG_RUNTIME_DIR (/run/user/<uid>, mode 0700) — present on both modern X11 and Wayland
    // sessions and consistent across terminal, desktop, and xdg-desktop-portal (Snap/Flatpak browsers).
    std::string runtimeDir = Util::envOr("XDG_RUNTIME_DIR");
    if (!runtimeDir.empty() && Util::dirExists(runtimeDir) && access(runtimeDir.c_str(), W_OK | X_OK) == 0) {
        std::string candidate = runtimeDir + "/openkogama-launcher.sock";
        if (candidate.size() < sizeof(sockaddr_un::sun_path)) {
            return candidate;
        }
    }
    return "/tmp/openkogama-launcher-" + std::to_string(static_cast<unsigned long>(getuid()));
}

std::vector<std::string> candidateSocketPaths() {
    std::vector<std::string> paths;
    auto addUnique = [&](std::string p) {
        if (p.empty() || p.size() >= sizeof(sockaddr_un::sun_path)) return;
        if (std::find(paths.begin(), paths.end(), p) == paths.end()) {
            paths.push_back(std::move(p));
        }
    };
    addUnique(primarySocketPath());
    addUnique("/tmp/openkogama-launcher-" + std::to_string(static_cast<unsigned long>(getuid())));
    std::string user = Util::envOr("USER");
    if (!user.empty()) {
        addUnique(Util::tempDir() + "/openkogama-launcher-" + user);
        addUnique("/tmp/openkogama-launcher-" + user);
    }
    return paths;
}

std::string currentStartupToken() {
    // Wayland uses XDG_ACTIVATION_TOKEN; X11 uses DESKTOP_STARTUP_ID.
    std::string tok = Util::envOr("XDG_ACTIVATION_TOKEN");
    if (tok.empty()) tok = Util::envOr("DESKTOP_STARTUP_ID");
    // Strip any newlines or control characters
    std::string clean;
    for (unsigned char c : tok) {
        if (c >= 0x20 && c < 0x7F && clean.size() < TokenLimit) {
            clean.push_back(static_cast<char>(c));
        }
    }
    return clean;
}

std::string desktopQuoted(const std::string &value) {
    std::string out = "\"";
    for (char c : value) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '`') out += "\\`";
        else if (c == '$') out += "\\$";
        else if (c == '%') out += "%%";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

bool connectWithTimeout(int fd, const sockaddr_un &addr, int timeoutMs) {
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int r = connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr));
    if (r == 0) {
        fcntl(fd, F_SETFL, flags);
        return true;
    }
    if (errno != EINPROGRESS && errno != EAGAIN) return false;
    pollfd pfd{fd, POLLOUT, 0};
    if (poll(&pfd, 1, timeoutMs) <= 0) return false;
    int err = 0;
    socklen_t len = sizeof(err);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) return false;
    fcntl(fd, F_SETFL, flags);
    return true;
}

bool sendToSocket(const std::string &path, const std::string &payload) {
    if (path.size() >= sizeof(sockaddr_un::sun_path)) return false;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    if (!connectWithTimeout(fd, addr, ConnectTimeoutMs)) {
        close(fd);
        return false;
    }
    int64_t deadline = Util::nowMs() + WriteTimeoutMs;
    size_t sent = 0;
    while (sent < payload.size()) {
        int64_t rem = deadline - Util::nowMs();
        if (rem <= 0) { close(fd); return false; }
        pollfd pfd{fd, POLLOUT, 0};
        if (poll(&pfd, 1, static_cast<int>(rem)) <= 0) { close(fd); return false; }
        ssize_t n = write(fd, payload.data() + sent, payload.size() - sent);
        if (n <= 0) { close(fd); return false; }
        sent += static_cast<size_t>(n);
    }
    shutdown(fd, SHUT_WR);
    close(fd);
    return true;
}

bool isDefaultHandlerRegistered() {
    GAppInfo *info = g_app_info_get_default_for_uri_scheme("openkogama");
    if (!info) info = g_app_info_get_default_for_type(SchemeMimeType, FALSE);
    if (!info) return false;
    const char *id = g_app_info_get_id(info);
    bool match = id && std::strcmp(id, DesktopFileName) == 0;
    g_object_unref(info);
    return match;
}

void ensureMimeappsDefault(const std::string &mimeappsPath) {
    bool ok = false;
    std::string raw = Util::readFile(mimeappsPath, &ok);
    GKeyFile *kf = g_key_file_new();
    if (ok && !raw.empty()) {
        g_key_file_load_from_data(kf, raw.c_str(), raw.size(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    }
    g_key_file_set_string(kf, "Default Applications", SchemeMimeType, DesktopFileName);
    g_key_file_set_string(kf, "Added Associations", SchemeMimeType,
                          (std::string(DesktopFileName) + ";").c_str());

    gsize outLen = 0;
    gchar *outData = g_key_file_to_data(kf, &outLen, nullptr);
    if (outData) {
        std::string next(outData, outLen);
        g_free(outData);
        if (!ok || next != raw) {
            auto slash = mimeappsPath.rfind('/');
            if (slash != std::string::npos) Util::ensureDir(mimeappsPath.substr(0, slash));
            Util::writeFileAtomic(mimeappsPath, next, 0644);
        }
    }
    g_key_file_free(kf);
}

} // namespace

namespace Links {

std::string find(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = Util::trim(argv[i] ? argv[i] : "");
        if (Util::startsWithI(arg, "openkogama:") && arg.size() <= LinkLimit) {
            return arg;
        }
    }
    return {};
}

std::string serverOf(const std::string &link) {
    Util::Url u = Util::Url::parse(link);
    if (!u.valid || u.scheme != "openkogama" || !Util::equalsI(u.host, "join")) return {};
    auto srv = u.queryParam("server");
    if (!srv) return {};
    return GameServer::addressOf(*srv);
}

std::string signInCodeOf(const std::string &link) {
    Util::Url u = Util::Url::parse(link);
    if (!u.valid || u.scheme != "openkogama" || !Util::equalsI(u.host, "signed-in")) return {};
    auto code = u.queryParam("code");
    if (!code) return {};
    return Util::trim(*code);
}

bool fromArchive(const std::string &urlStr) {
    Util::Url u = Util::Url::parse(urlStr);
    if (!u.valid || u.scheme != "https" || u.host.empty()) return false;
    std::string host = Util::toLower(u.host);
    for (std::string_view allowed : {"openkogama.org", "archive.org"}) {
        if (host == allowed || Util::endsWith(host, "." + std::string(allowed))) {
            return true;
        }
    }
    return false;
}

std::optional<ImportRequest> importOf(const std::string &link) {
    Util::Url u = Util::Url::parse(link);
    if (!u.valid || u.scheme != "openkogama" || !Util::equalsI(u.host, "import")) return std::nullopt;

    ImportRequest req;
    for (const auto &[k, v] : u.queryItems()) {
        if (k == "kind") req.kind = Util::toLower(Util::trim(v));
        else if (k == "name") req.name = Util::trim(v);
        else if (k == "scale") req.scale = Util::trim(v);
        else if (k == "sha256") req.sha256 = Util::toLower(Util::trim(v));
        else if (k == "url") {
            std::string trimmed = Util::trim(v);
            if (fromArchive(trimmed)) req.urls.push_back(trimmed);
        } else if (k == "offset") {
            char *end = nullptr;
            long long val = std::strtoll(v.c_str(), &end, 10);
            if (end && *end == '\0' && val >= 0) req.offset = val;
        } else if (k == "length") {
            char *end = nullptr;
            long long val = std::strtoll(v.c_str(), &end, 10);
            if (end && *end == '\0' && val > 0) req.length = val;
        }
    }
    if (req.kind != "map" && req.kind != "model" && req.kind != "avatar" && req.kind != "item") {
        return std::nullopt;
    }
    if (req.urls.empty()) return std::nullopt;
    return req;
}

bool forward(const std::string &link) {
    std::string payload = link + "\n";
    std::string tok = currentStartupToken();
    if (!tok.empty()) {
        payload += "startup-id:" + tok + "\n";
    }
    for (const auto &path : candidateSocketPaths()) {
        if (sendToSocket(path, payload)) return true;
    }
    return false;
}

void listen(std::function<void(const std::string &)> onOpen) {
    stopListening();
    g_onOpen = std::move(onOpen);
    g_socketPath = primarySocketPath();
    if (g_socketPath.size() >= sizeof(sockaddr_un::sun_path)) return;

    // Remove stale socket if nobody is listening on it
    if (Util::fileExists(g_socketPath) || access(g_socketPath.c_str(), F_OK) == 0) {
        int probe = socket(AF_UNIX, SOCK_STREAM, 0);
        if (probe >= 0) {
            sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            std::strncpy(addr.sun_path, g_socketPath.c_str(), sizeof(addr.sun_path) - 1);
            if (!connectWithTimeout(probe, addr, 150)) {
                unlink(g_socketPath.c_str());
            }
            close(probe);
        }
    }

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, g_socketPath.c_str(), sizeof(addr.sun_path) - 1);
    if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return;
    }
    chmod(g_socketPath.c_str(), 0600);
    if (::listen(fd, 8) != 0) {
        close(fd);
        unlink(g_socketPath.c_str());
        return;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    g_listenFd = fd;

    g_listenWatch = g_unix_fd_add(
        fd, G_IO_IN,
        [](gint listenFd, GIOCondition, gpointer) -> gboolean {
            for (;;) {
                int cfd = accept(listenFd, nullptr, nullptr);
                if (cfd < 0) break;
                int cf = fcntl(cfd, F_GETFL, 0);
                fcntl(cfd, F_SETFL, cf | O_NONBLOCK);
                std::string buf;
                int64_t deadline = Util::nowMs() + 500;
                char tmp[1024];
                while (Util::nowMs() < deadline && buf.size() <= LinkLimit + TokenLimit + 64) {
                    pollfd pfd{cfd, POLLIN, 0};
                    int waitMs = buf.find('\n') != std::string::npos ? 15 : 50;
                    if (poll(&pfd, 1, waitMs) <= 0) break;
                    ssize_t n = read(cfd, tmp, sizeof(tmp));
                    if (n <= 0) break;
                    buf.append(tmp, static_cast<size_t>(n));
                }
                close(cfd);

                auto nl = buf.find('\n');
                if (nl != std::string::npos && nl <= LinkLimit) {
                    std::string link = Util::trim(buf.substr(0, nl));
                    std::string tok;
                    std::string rest = buf.substr(nl + 1);
                    auto nl2 = rest.find('\n');
                    std::string line2 = Util::trim(nl2 != std::string::npos ? rest.substr(0, nl2) : rest);
                    if (Util::startsWith(line2, "startup-id:")) {
                        tok = Util::trim(line2.substr(std::strlen("startup-id:")));
                    }
                    if (!link.empty() && g_onOpen) {
                        Util::postToMain([link = std::move(link), tok = std::move(tok)]() {
                            if (!tok.empty()) g_startupToken = tok;
                            if (g_onOpen) g_onOpen(link);
                        });
                    }
                }
            }
            return G_SOURCE_CONTINUE;
        },
        nullptr);
}

void stopListening() {
    if (g_listenWatch) {
        g_source_remove(g_listenWatch);
        g_listenWatch = 0;
    }
    if (g_listenFd >= 0) {
        close(g_listenFd);
        g_listenFd = -1;
        if (!g_socketPath.empty()) unlink(g_socketPath.c_str());
    }
    g_startupToken.clear();
    g_onOpen = nullptr;
}

std::string takeStartupToken() {
    std::string tok = std::move(g_startupToken);
    g_startupToken.clear();
    return tok;
}

void registerSchemeFor(const std::string &execPath) {
    if (execPath.empty()) return;

    std::string home = Util::envOr("HOME");
    if (home.empty()) return;

    std::string xdgData = Util::envOr("XDG_DATA_HOME");
    if (xdgData.empty()) xdgData = home + "/.local/share";
    std::string xdgConfig = Util::envOr("XDG_CONFIG_HOME");
    if (xdgConfig.empty()) xdgConfig = home + "/.config";

    std::string appsDir = xdgData + "/applications";
    if (!Util::ensureDir(appsDir)) return;

    std::string iconDir = xdgData + "/icons/hicolor/192x192/apps";
    std::string iconPath = iconDir + "/openkogama-launcher.png";
    if (!Util::fileExists(iconPath)) {
        if (auto logo = Resources::get("/logo.png")) {
            Util::ensureDir(iconDir);
            Util::writeFileAtomic(iconPath, std::string_view(reinterpret_cast<const char *>(logo->data()), logo->size()), 0644);
        }
    }

    std::string desktop =
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=OpenKogama\n"
        "Comment=Play classic KoGaMa versions, join servers and manage your worlds\n"
        "Exec=" + desktopQuoted(execPath) + " %u\n"
        "Icon=openkogama-launcher\n"
        "Terminal=false\n"
        "Categories=Game;\n"
        "MimeType=" + std::string(SchemeMimeType) + ";\n"
        "StartupWMClass=openkogama-launcher\n"
        "StartupNotify=false\n";

    std::string desktopPath = appsDir + "/" + DesktopFileName;
    bool ok = false;
    bool desktopCurrent = (Util::readFile(desktopPath, &ok) == desktop && ok);
    bool mimeCurrent = desktopCurrent && isDefaultHandlerRegistered();
    if (desktopCurrent && mimeCurrent) return;

    if (!desktopCurrent) {
        if (!Util::writeFileAtomic(desktopPath, desktop, 0644)) return;
    }

    // 1. Register directly via GLib/GIO (updates ~/.config/mimeapps.list used by GTK,
    //    GNOME, Firefox, Chromium, and xdg-desktop-portal on both X11 and Wayland).
    if (GDesktopAppInfo *appInfo = g_desktop_app_info_new_from_filename(desktopPath.c_str())) {
        g_app_info_set_as_default_for_type(G_APP_INFO(appInfo), SchemeMimeType, nullptr);
        g_object_unref(appInfo);
    }

    // 2. Ensure mimeapps.list explicitly maps x-scheme-handler/openkogama even on minimal WMs
    //    (Hyprland, Sway, i3) where GIO's default lookup may not create the entry.
    ensureMimeappsDefault(xdgConfig + "/mimeapps.list");
    std::string legacyMimeapps = appsDir + "/mimeapps.list";
    if (Util::fileExists(legacyMimeapps)) {
        ensureMimeappsDefault(legacyMimeapps);
    }

    // 3. Also notify xdg-mime (KDE / XFCE / xdg-open) and rebuild mimeinfo.cache (portals / browsers).
    ChildProcess xdg;
    xdg.setProgram("xdg-mime");
    xdg.setArguments({"default", DesktopFileName, SchemeMimeType});
    xdg.runSync(3000);

    ChildProcess upd;
    upd.setProgram("update-desktop-database");
    upd.setArguments({appsDir});
    upd.runSync(3000);
}

void registerScheme() {
    std::string target = Util::envOr("APPIMAGE");
    if (target.empty() || !Util::fileExists(target)) {
        target = Util::envOr("OPENKOGAMA_LAUNCHER_EXE");
    }
    if (target.empty() || !Util::fileExists(target)) {
        target = Util::executablePath();
    }
    registerSchemeFor(target);
}

} // namespace Links
