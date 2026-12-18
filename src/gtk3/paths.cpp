#include "paths.h"
#include "core/util.h"

#include <cstdlib>

namespace {

std::string g_dataOverride;

std::string bundled(const std::string &name) {
    std::string beside = Util::executableDir() + "/" + name;
    if (Util::dirExists(beside)) return beside;
    return Paths::data() + "/" + name;
}

} // namespace

namespace Paths {

void setDataOverride(const std::string &dir) {
    g_dataOverride = dir;
}

std::string data() {
    if (!g_dataOverride.empty()) return g_dataOverride;
    std::string base = Util::envOr("XDG_DATA_HOME");
    if (base.empty()) {
        std::string home = Util::envOr("HOME", "/tmp");
        base = home + "/.local/share";
    }
    return base + "/OpenKogama/OpenKogama Launcher";
}

std::string instances() { return data() + "/instances"; }
std::string mods() { return data() + "/mods"; }
std::string player() { return bundled("player") + "/openkogama-player.exe"; }
std::string server() { return bundled("server"); }
std::string serverData() { return data() + "/server"; }

} // namespace Paths
