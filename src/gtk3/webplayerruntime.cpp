#include "webplayerruntime.h"
#include "gameruntime.h"
#include "core/gtkutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/util.h"
#include "core/ziputil.h"

#include <algorithm>
#include <atomic>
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

} // namespace WebPlayerRuntime
