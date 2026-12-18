#include "webplayerruntime.h"
#include "gameruntime.h"
#include "core/gtkutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/process.h"
#include "core/util.h"
#include "core/ziputil.h"

#include <arpa/inet.h>
#include <glib-unix.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <vector>

namespace {

struct Piece {
    const char *url;
    const char *sha256;
    std::vector<const char *> files;
};

const Piece BaseRuntime = {
    "https://cdn.openkogama.org/webplayer/unity-webplayer-4.6.6f2-win.zip",
    "ae15b89a3cb3bd37401bcba04a94daf6617414ae547e9c1e78d89f2ec7f1a056",
    {
        "loader/npUnity3D32.dll",
        "player/Stable3.x.x/webplayer_win.dll",
        "mono/Stable3.x.x/mono-1-vc.dll",
    },
};

const Piece Unity5Runtime = {
    "https://cdn.openkogama.org/webplayer/unity-webplayer-stable5-5.3.8f1-win.zip",
    "26128d29a20980e2fef2e2ca253796b456e231c20bc351cc6702d838214d5399",
    {
        "player/Stable5.x.x/webplayer_win.dll",
        "mono/Stable5.x.x/mono-1-vc.dll",
    },
};

std::string runtimeRoot() {
    return GameRuntime::gameHome() + "/AppData/LocalLow/Unity/WebPlayer";
}

bool pieceInstalled(const Piece &piece) {
    std::string root = runtimeRoot();
    for (const char *f : piece.files) {
        if (!Util::fileExists(root + "/" + f)) return false;
    }
    return true;
}

std::string engineFamily(const std::string &file) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return {};
    char buf[64] = {};
    f.read(buf, sizeof(buf));
    std::streamsize n = f.gcount();
    if (n <= 6) return {};
    std::string_view sv(buf, static_cast<size_t>(n));
    size_t nul = sv.find('\0');
    if (nul == std::string_view::npos || nul + 5 >= sv.size()) return {};
    size_t start = nul + 5;
    size_t end = sv.find('\0', start);
    if (end == std::string_view::npos) end = sv.size();
    return std::string(sv.substr(start, end - start));
}

bool installPiece(GtkWindow *parent, const Piece &piece) {
    if (pieceInstalled(piece)) return true;

    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("WebPlayerRuntime", "Unity Web Player").c_str(),
        parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("WebPlayerRuntime", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 380, 130);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 8);

    GtkWidget *lbl = GtkUtil::makeLabel(I18n::tr("WebPlayerRuntime", "Downloading Unity Web Player runtime..."), true);
    GtkWidget *bar = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(content), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), bar, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    bool cancelled = false;
    g_signal_connect(dlg, "response", G_CALLBACK(+[](GtkDialog *, gint, gpointer data) {
        *static_cast<bool *>(data) = true;
    }), &cancelled);

    HttpRequest req;
    req.url = piece.url;
    req.followRedirects = true;
    req.timeoutMs = 120000;

    std::atomic<bool> done{false};
    HttpResponse res;
    auto handle = Http::async(
        req,
        [&](HttpResponse r) {
            res = std::move(r);
            done.store(true, std::memory_order_release);
        },
        [&](int64_t cur, int64_t total) {
            if (total > 0) {
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar),
                                              std::clamp(static_cast<double>(cur) / total, 0.0, 1.0));
            }
        });

    while (!done.load(std::memory_order_acquire)) {
        if (cancelled) handle->cancel();
        g_main_context_iteration(g_main_context_default(), TRUE);
    }
    gtk_widget_destroy(dlg);

    if (cancelled || !res.ok()) return false;
    if (Util::toLower(Util::sha256Hex(res.body)) != piece.sha256) {
        GtkUtil::warningBox(parent, I18n::tr("WebPlayerRuntime", "Unity Web Player"),
                            I18n::tr("WebPlayerRuntime", "Downloaded runtime failed checksum verification."));
        return false;
    }

    ZipArchive zip;
    if (!zip.openMemory(res.body) || !zip.extractAll(runtimeRoot())) {
        GtkUtil::warningBox(parent, I18n::tr("WebPlayerRuntime", "Unity Web Player"),
                            I18n::tr("WebPlayerRuntime", "Could not extract Unity Web Player runtime."));
        return false;
    }
    return pieceInstalled(piece);
}

void registerRuntime() {
    static bool done = false;
    if (done) return;
    const std::string key = R"(HKEY_CURRENT_USER\Software\Unity\WebPlayer)";
    const std::string dir = GameRuntime::windowsPath(runtimeRoot());
    if (GameRuntime::registryValue(key, "Directory") != dir) {
        GameRuntime::setRegistryValue(key, "Directory", dir);
        GameRuntime::setRegistryValue(key, "UnityWebPlayerReleaseChannel", "Stable");
        GameRuntime::setRegistryValue(key, "UnityWebPlayerDevelopment", "no");
    }
    done = true;
}

constexpr int PolicyPort = 843;
constexpr const char *PolicyXml =
    "<?xml version=\"1.0\"?><cross-domain-policy><allow-access-from domain=\"*\" to-ports=\"*\"/></cross-domain-policy>";

struct PolicyListener {
    int fd = -1;
    unsigned int watch = 0;
};

std::vector<PolicyListener> g_policyListeners;

int unprivilegedPortStart() {
    bool ok = false;
    std::string raw = Util::readFile("/proc/sys/net/ipv4/ip_unprivileged_port_start", &ok);
    if (!ok) return 1024;
    char *end = nullptr;
    long v = std::strtol(Util::trim(raw).c_str(), &end, 10);
    return (end && *end == '\0' && v >= 0 && v <= 65535) ? static_cast<int>(v) : 1024;
}

bool isTcpPortListening(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));

    int r = connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
    bool open = false;
    if (r == 0) {
        open = true;
    } else if (errno == EINPROGRESS) {
        pollfd pfd{fd, POLLOUT, 0};
        if (poll(&pfd, 1, 150) > 0) {
            int err = 0;
            socklen_t len = sizeof(err);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0) {
                open = true;
            }
        }
    }
    close(fd);
    return open;
}

bool startPolicyListenerOn(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 || ::listen(fd, 8) != 0) {
        close(fd);
        return false;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    unsigned int watch = g_unix_fd_add(
        fd, G_IO_IN,
        [](gint listenFd, GIOCondition, gpointer) -> gboolean {
            for (;;) {
                int cfd = accept(listenFd, nullptr, nullptr);
                if (cfd < 0) break;
                int cf = fcntl(cfd, F_GETFL, 0);
                fcntl(cfd, F_SETFL, cf | O_NONBLOCK);
                std::string req;
                char tmp[256];
                int64_t deadline = Util::nowMs() + 500;
                while (Util::nowMs() < deadline && req.size() < 1024) {
                    pollfd pfd{cfd, POLLIN, 0};
                    if (poll(&pfd, 1, 50) <= 0) break;
                    ssize_t n = read(cfd, tmp, sizeof(tmp));
                    if (n <= 0) break;
                    req.append(tmp, static_cast<size_t>(n));
                    if (req.find('\0') != std::string::npos) break;
                }
                if (Util::startsWith(req, "<policy-file-request/>")) {
                    size_t len = std::strlen(PolicyXml) + 1; // include trailing NUL
                    if (write(cfd, PolicyXml, len) < 0) {}
                }
                close(cfd);
            }
            return G_SOURCE_CONTINUE;
        },
        nullptr);

    g_policyListeners.push_back({fd, watch});
    return true;
}

bool startFallbackPolicyServer() {
    if (isTcpPortListening(PolicyPort)) return true;
    bool ok = startPolicyListenerOn(PolicyPort);
    if (ok) {
        startPolicyListenerOn(844);
        startPolicyListenerOn(845);
    }
    return ok;
}

bool enablePort843WithPkexec() {
    auto proc = std::make_shared<ChildProcess>();
    proc->setProgram("pkexec");
    proc->setArguments({
        "sh", "-c",
        "printf 'net.ipv4.ip_unprivileged_port_start=843\\n' > /etc/sysctl.d/99-openkogama-webplayer.conf "
        "&& sysctl -w net.ipv4.ip_unprivileged_port_start=843"
    });
    proc->setMergeChannels(true);

    bool done = false;
    int code = -1;
    proc->onFinished = [&](int exitCode, bool) {
        code = exitCode;
        done = true;
    };
    if (!proc->start()) return false;
    while (!done) {
        g_main_context_iteration(g_main_context_default(), TRUE);
    }
    return code == 0 && unprivilegedPortStart() <= PolicyPort;
}

} // namespace

namespace WebPlayerRuntime {

bool isWebPlayerFile(const std::string &name) {
    return Util::endsWithI(name, ".unityweb") || Util::endsWithI(name, ".unity3d");
}

bool ensureInstalled(GtkWindow *parent, const std::string &file) {
    if (!GameRuntime::ensureAvailable(parent)) return false;
    if (!installPiece(parent, BaseRuntime)) return false;
    if (engineFamily(file) == "5.x.x") {
        if (!installPiece(parent, Unity5Runtime)) return false;
    }
    registerRuntime();
    return true;
}

bool ensurePolicyPort(GtkWindow *parent) {
    if (GtkUtil::headlessTestMode()) return true;
    if (isTcpPortListening(PolicyPort)) return true;

    if (unprivilegedPortStart() <= PolicyPort) {
        startFallbackPolicyServer();
        return true;
    }

    GtkWidget *dlg = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(dlg), I18n::tr("WebPlayerRuntime", "Unity Web Player").c_str());
    gtk_window_set_transient_for(GTK_WINDOW(dlg), parent);
    gtk_window_set_modal(GTK_WINDOW(dlg), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dlg), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 460, -1);

    gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("WebPlayerRuntime", "Cancel").c_str(), GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(dlg), I18n::tr("WebPlayerRuntime", "Launch anyway").c_str(), 1);
    GtkWidget *enableBtn = gtk_dialog_add_button(
        GTK_DIALOG(dlg), I18n::tr("WebPlayerRuntime", "Enable port 843").c_str(), 2);
    GtkUtil::addClass(enableBtn, "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), 2);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 8);

    std::string msg = I18n::tr(
        "WebPlayerRuntime",
        "Older Unity Web Player versions (such as 1.9.0.1) need TCP port 843 for their socket policy, "
        "otherwise the game shows \"Connection Lost\".\n\n"
        "Linux restricts ports below 1024 by default. Enable port 843 now? "
        "(Standard system ports like 22, 80, and 443 stay protected.)");
    gtk_box_pack_start(GTK_BOX(area), GtkUtil::makeLabel(msg, true), FALSE, FALSE, 0);

    gtk_widget_show_all(dlg);
    gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);

    if (resp == GTK_RESPONSE_CANCEL || resp == GTK_RESPONSE_DELETE_EVENT) return false;
    if (resp == 1) return true;

    if (!enablePort843WithPkexec()) {
        GtkUtil::warningBox(
            parent,
            I18n::tr("WebPlayerRuntime", "Unity Web Player"),
            I18n::tr("WebPlayerRuntime",
                     "Could not enable port 843 automatically.\n\n"
                     "You can enable it manually in a terminal:\n"
                     "echo 'net.ipv4.ip_unprivileged_port_start=843' | sudo tee /etc/sysctl.d/99-openkogama-webplayer.conf\n"
                     "sudo sysctl --system"));
        return false;
    }

    startFallbackPolicyServer();
    return true;
}

void stopPolicyServer() {
    for (auto &l : g_policyListeners) {
        if (l.watch) g_source_remove(l.watch);
        if (l.fd >= 0) close(l.fd);
    }
    g_policyListeners.clear();
}

} // namespace WebPlayerRuntime
