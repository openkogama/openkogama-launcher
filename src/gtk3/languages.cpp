#include "languages.h"
#include "settings.h"
#include "core/i18n.h"
#include "core/resources.h"
#include "core/util.h"

#include <algorithm>
#include <unordered_map>

namespace {

const std::unordered_map<std::string, std::string> NativeNames = {
    {"en", "English"},
    {"es", "Español"},
    {"fr", "Français"},
    {"pl", "Polski"},
    {"ru", "Русский"},
    {"tr", "Türkçe"},
    {"de", "Deutsch"},
    {"pt", "Português"},
    {"pt_BR", "Português (Brasil)"},
    {"it", "Italiano"},
    {"nl", "Nederlands"},
    {"uk", "Українська"},
    {"cs", "Čeština"},
    {"ja", "日本語"},
    {"ko", "한국어"},
    {"zh", "中文"},
};

int g_nextLangListener = 1;
std::unordered_map<int, std::function<void()>> g_langListeners;

} // namespace

namespace Languages {

std::vector<std::string> available() {
    std::vector<std::string> codes;
    for (const auto &path : Resources::list("/i18n/launcher_")) {
        if (!Util::endsWith(path, ".ts")) continue;
        std::string code = path.substr(std::string_view("/i18n/launcher_").size());
        code.resize(code.size() - 3);
        if (!code.empty()) codes.push_back(code);
    }
    std::sort(codes.begin(), codes.end());
    return codes;
}

std::string nameOf(const std::string &code) {
    auto it = NativeNames.find(code);
    if (it != NativeNames.end()) return it->second;
    auto sep = code.find_first_of("_-");
    if (sep != std::string::npos) {
        auto it2 = NativeNames.find(code.substr(0, sep));
        if (it2 != NativeNames.end()) return it2->second;
    }
    return code;
}

std::string current() {
    std::string lang = I18n::activeLanguage();
    return Util::replaceAll(lang, "_", "-");
}

void install() {
    I18n::load(Settings::language());
}

void reload() {
    I18n::load(Settings::language());
    auto copy = g_langListeners;
    for (const auto &[_, cb] : copy) {
        if (cb) cb();
    }
}

int addChangedListener(std::function<void()> cb) {
    int id = g_nextLangListener++;
    g_langListeners[id] = std::move(cb);
    return id;
}

void removeChangedListener(int id) {
    g_langListeners.erase(id);
}

} // namespace Languages
