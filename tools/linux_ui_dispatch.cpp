// Native runtime UI backend dispatcher for hybrid Linux packages.
// Chooses between sibling openkogama-launcher-gtk3 and openkogama-launcher-qt6
// based on user override (--ui / OPENKOGAMA_UI), desktop environment (KDE/LXQt -> Qt6,
// GNOME/XFCE/GTK -> GTK3), and live shared-library availability via dlopen.

#include <dlfcn.h>
#include <limits.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool contains(const std::string &haystack, const char *needle) {
    return haystack.find(needle) != std::string::npos;
}

std::string selfPath() {
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return {};
    buf[n] = '\0';
    return std::string(buf);
}

bool isExecutable(const std::string &path) {
    return !path.empty() && access(path.c_str(), X_OK) == 0;
}

bool canLoadLib(const char *soname) {
    void *h = dlopen(soname, RTLD_LAZY | RTLD_LOCAL);
    if (!h) return false;
    dlclose(h);
    return true;
}

bool gtk3RuntimeReady() {
    if (const char *skip = std::getenv("OPENKOGAMA_TEST_NO_GTK3"); skip && *skip == '1') {
        return false;
    }
    return canLoadLib("libgtk-3.so.0") && canLoadLib("libcurl.so.4");
}

bool prefersQtDesktop() {
    std::string combined;
    if (const char *d = std::getenv("XDG_CURRENT_DESKTOP")) {
        combined += toLower(d);
        combined += ':';
    }
    if (const char *s = std::getenv("DESKTOP_SESSION")) {
        combined += toLower(s);
    }
    if (combined.empty()) return false;
    return contains(combined, "kde") || contains(combined, "plasma") || contains(combined, "lxqt");
}

std::string normalizeChoice(const std::string &raw) {
    std::string v = toLower(raw);
    if (v == "gtk" || v == "gtk3") return "gtk3";
    if (v == "qt" || v == "qt6") return "qt6";
    return {};
}

} // namespace

int main(int argc, char *argv[]) {
    std::string exe = selfPath();
    std::string dir = ".";
    if (auto slash = exe.rfind('/'); slash != std::string::npos) {
        dir = exe.substr(0, slash);
    }

    const std::string gtk3Bin = dir + "/openkogama-launcher-gtk3";
    const std::string qt6Bin = dir + "/openkogama-launcher-qt6";
    const bool hasGtk3 = isExecutable(gtk3Bin);
    const bool hasQt6 = isExecutable(qt6Bin);

    std::string overrideUi;
    if (const char *envUi = std::getenv("OPENKOGAMA_UI")) {
        overrideUi = normalizeChoice(envUi);
    }

    bool printOnly = false;
    std::vector<char *> forwardArgs;
    forwardArgs.reserve(static_cast<size_t>(argc) + 1);
    forwardArgs.push_back(argv[0]);

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--print-ui") {
            printOnly = true;
            continue;
        }
        if (arg.rfind("--ui=", 0) == 0) {
            overrideUi = normalizeChoice(arg.substr(5));
            continue;
        }
        if (arg == "--ui" && i + 1 < argc) {
            overrideUi = normalizeChoice(argv[++i]);
            continue;
        }
        forwardArgs.push_back(argv[i]);
    }

    // Decide primary and fallback backend
    std::string first;
    std::string second;

    if (overrideUi == "gtk3") {
        first = hasGtk3 ? gtk3Bin : qt6Bin;
        second = hasQt6 ? qt6Bin : std::string();
    } else if (overrideUi == "qt6") {
        first = hasQt6 ? qt6Bin : gtk3Bin;
        second = hasGtk3 ? gtk3Bin : std::string();
    } else if (prefersQtDesktop()) {
        // KDE Plasma / LXQt: prefer Qt6, fallback to GTK3
        if (hasQt6) {
            first = qt6Bin;
            if (hasGtk3 && gtk3RuntimeReady()) second = gtk3Bin;
        } else if (hasGtk3) {
            first = gtk3Bin;
        }
    } else {
        // GNOME / XFCE / Cinnamon / MATE / other desktops: prefer GTK3 if system GTK3 runtime loads cleanly,
        // otherwise fall back seamlessly to the bundled Qt6 binary.
        if (hasGtk3 && gtk3RuntimeReady()) {
            first = gtk3Bin;
            if (hasQt6) second = qt6Bin;
        } else if (hasQt6) {
            first = qt6Bin;
        } else if (hasGtk3) {
            first = gtk3Bin;
        }
    }

    if (first.empty()) {
        std::fprintf(stderr, "openkogama-launcher: neither openkogama-launcher-gtk3 nor openkogama-launcher-qt6 found in %s\n",
                     dir.c_str());
        return 127;
    }

    if (printOnly) {
        const char *tag = (first == gtk3Bin) ? "gtk3" : "qt6";
        std::printf("%s\n", tag);
        return 0;
    }

    // Preserve wrapper path for openkogama:// desktop registration when running outside an AppImage
    if (!std::getenv("APPIMAGE") && !exe.empty()) {
        setenv("OPENKOGAMA_LAUNCHER_EXE", exe.c_str(), 0);
    }

    forwardArgs[0] = first.data();
    forwardArgs.push_back(nullptr);
    execv(first.c_str(), forwardArgs.data());

    if (!second.empty() && second != first) {
        forwardArgs[0] = second.data();
        execv(second.c_str(), forwardArgs.data());
    }

    std::perror("openkogama-launcher: execv failed");
    return 127;
}
