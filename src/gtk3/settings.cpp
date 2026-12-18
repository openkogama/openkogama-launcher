#include "settings.h"
#include "paths.h"
#include "tunnel.h"
#include "core/util.h"

#include <glib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <sstream>

namespace {

std::string iniPath() {
    return Paths::data() + "/settings.ini";
}

// Simple section/key INI store compatible with Qt's QSettings::IniFormat.
struct IniStore {
    std::map<std::string, std::map<std::string, std::string>> sections;

    static std::string unescapeQt(const std::string &v) {
        std::string s = Util::trim(v);
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
            s = s.substr(1, s.size() - 2);
        }
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                char n = s[i + 1];
                if (n == 'n') { out.push_back('\n'); ++i; continue; }
                if (n == 'r') { out.push_back('\r'); ++i; continue; }
                if (n == 't') { out.push_back('\t'); ++i; continue; }
                if (n == '\\') { out.push_back('\\'); ++i; continue; }
                if (n == '"') { out.push_back('"'); ++i; continue; }
                if (n == 'x' && i + 3 < s.size()) {
                    char hex[3] = {s[i + 2], s[i + 3], '\0'};
                    out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
                    i += 3;
                    continue;
                }
            }
            out.push_back(s[i]);
        }
        return out;
    }

    static std::string escapeValue(const std::string &v) {
        bool needQuote = false;
        for (unsigned char c : v) {
            if (c < 0x20 || c == '"' || c == '\\' || c == ';' || c == '#' || c == '=') {
                needQuote = true;
                break;
            }
        }
        if (!v.empty() && (v.front() == ' ' || v.back() == ' ')) needQuote = true;
        if (!needQuote) return v;
        std::string out = "\"";
        for (unsigned char c : v) {
            if (c == '\\') out += "\\\\";
            else if (c == '"') out += "\\\"";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else out.push_back(static_cast<char>(c));
        }
        out.push_back('"');
        return out;
    }

    void load() {
        sections.clear();
        bool ok = false;
        std::string content = Util::readFile(iniPath(), &ok);
        if (!ok) return;
        std::string current = "General";
        std::istringstream iss(content);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string trimmed = Util::trim(line);
            if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') continue;
            if (trimmed.front() == '[' && trimmed.back() == ']') {
                current = Util::trim(trimmed.substr(1, trimmed.size() - 2));
                continue;
            }
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = Util::trim(line.substr(0, eq));
            // Normalize Qt's Windows-style backslash array separators (1\name -> 1/name)
            for (char &c : key) {
                if (c == '\\') c = '/';
            }
            std::string rawVal = Util::trim(line.substr(eq + 1));
            sections[current][key] = rawVal;
        }
    }

    void save() const {
        std::ostringstream oss;
        for (const auto &[sec, kvs] : sections) {
            if (kvs.empty()) continue;
            oss << "[" << sec << "]\n";
            for (const auto &[k, v] : kvs) {
                oss << k << "=" << v << "\n";
            }
            oss << "\n";
        }
        Util::writeFileAtomic(iniPath(), oss.str());
    }

    std::string getString(const std::string &sec, const std::string &key, const std::string &def = {}) const {
        auto sit = sections.find(sec);
        if (sit == sections.end()) return def;
        auto kit = sit->second.find(key);
        if (kit == sit->second.end()) return def;
        const std::string &raw = kit->second;
        if (raw == "@Invalid()") return def;
        return unescapeQt(raw);
    }

    void setString(const std::string &sec, const std::string &key, const std::string &val) {
        sections[sec][key] = escapeValue(val);
    }

    void remove(const std::string &sec, const std::string &key) {
        auto sit = sections.find(sec);
        if (sit != sections.end()) sit->second.erase(key);
    }

    bool getBool(const std::string &sec, const std::string &key, bool def) const {
        std::string s = Util::toLower(getString(sec, key, def ? "true" : "false"));
        if (s == "true" || s == "1" || s == "yes") return true;
        if (s == "false" || s == "0" || s == "no") return false;
        return def;
    }

    void setBool(const std::string &sec, const std::string &key, bool val) {
        sections[sec][key] = val ? "true" : "false";
    }

    int getInt(const std::string &sec, const std::string &key, int def) const {
        std::string s = getString(sec, key);
        if (s.empty()) return def;
        char *end = nullptr;
        long v = std::strtol(s.c_str(), &end, 10);
        if (!end || *end != '\0') return def;
        return static_cast<int>(v);
    }

    void setInt(const std::string &sec, const std::string &key, int val) {
        sections[sec][key] = std::to_string(val);
    }

    std::string getBytes(const std::string &sec, const std::string &key) const {
        auto sit = sections.find(sec);
        if (sit == sections.end()) return {};
        auto kit = sit->second.find(key);
        if (kit == sit->second.end()) return {};
        const std::string &raw = kit->second;
        if (Util::startsWith(raw, "b64:")) {
            return Util::base64Decode(raw.substr(4));
        }
        if (Util::startsWith(raw, "@ByteArray(") && raw.back() == ')') {
            return unescapeQt(raw.substr(11, raw.size() - 12));
        }
        return {};
    }

    void setBytes(const std::string &sec, const std::string &key, const std::string &bytes) {
        if (bytes.empty()) {
            sections[sec].erase(key);
        } else {
            sections[sec][key] = "b64:" + Util::base64Encode(bytes);
        }
    }

    std::vector<std::string> getStringList(const std::string &sec, const std::string &key) const {
        std::string val = getString(sec, key);
        if (val.empty() || val == "@Invalid()") return {};
        std::vector<std::string> out;
        for (const auto &p : Util::split(val, ',', true)) {
            std::string t = Util::trim(p);
            if (!t.empty()) out.push_back(t);
        }
        return out;
    }

    void setStringList(const std::string &sec, const std::string &key, const std::vector<std::string> &list) {
        if (list.empty()) {
            sections[sec].erase(key);
        } else {
            setString(sec, key, Util::join(list, ", "));
        }
    }
};

IniStore loadIni() {
    IniStore s;
    s.load();
    return s;
}

std::string normalizeAddress(const std::string &text, bool allowImplicitScheme) {
    std::string trimmed = Util::trim(text);
    if (trimmed.empty()) return {};
    if (Tunnel::isAddress(trimmed)) {
        return Tunnel::address(Tunnel::code(trimmed));
    }
    bool hadScheme = trimmed.find("://") != std::string::npos;
    std::string candidate = hadScheme ? trimmed : (allowImplicitScheme ? "http://" + trimmed : trimmed);
    Util::Url u = Util::Url::parse(candidate);
    if (!u.valid) return {};
    if (u.scheme != "http" && u.scheme != "https") return {};
    if (u.host.empty() || !u.userInfo.empty() || !u.query.empty() || !u.fragment.empty()) return {};
    if (u.port == 0) return {};
    if (!u.path.empty() && u.path != "/") return {};
    if (!hadScheme && allowImplicitScheme && u.port == -1) {
        u.port = 8080;
    }
    u.path.clear();
    return u.toString(false);
}

} // namespace

bool GameServer::accepts(const std::string &version) const {
    if (clients.empty()) return true;
    Util::Version v = Util::Version::parse(version);
    for (const auto &entry : clients) {
        std::string trimmed = Util::trim(entry);
        auto dash = trimmed.find('-');
        if (dash != std::string::npos) {
            Util::Version low = Util::Version::parse(Util::trim(trimmed.substr(0, dash)));
            Util::Version high = Util::Version::parse(Util::trim(trimmed.substr(dash + 1)));
            if (low.valid() && high.valid()) {
                if (v.valid() && low <= v && v <= high) return true;
                continue;
            }
        }
        if (trimmed == version) return true;
    }
    return false;
}

std::string GameServer::addressOf(const std::string &text) {
    return normalizeAddress(text, false);
}

namespace Settings {

std::vector<GameServer> servers() {
    auto ini = loadIni();
    int count = ini.getInt("servers", "size", 0);
    std::vector<GameServer> list;
    for (int i = 1; i <= count; ++i) {
        std::string prefix = std::to_string(i) + "/";
        std::string addr = normalizeAddress(ini.getString("servers", prefix + "address"), true);
        if (addr.empty()) continue;
        GameServer gs;
        gs.name = ini.getString("servers", prefix + "name");
        gs.address = addr;
        gs.title = ini.getString("servers", prefix + "title");
        gs.thumbnail = ini.getBytes("servers", prefix + "thumbnail");
        gs.clients = ini.getStringList("servers", prefix + "clients");
        list.push_back(std::move(gs));
    }
    return list;
}

void setServers(const std::vector<GameServer> &list) {
    auto ini = loadIni();
    ini.sections.erase("servers");
    ini.setInt("servers", "size", static_cast<int>(list.size()));
    for (size_t i = 0; i < list.size(); ++i) {
        std::string prefix = std::to_string(i + 1) + "/";
        ini.setString("servers", prefix + "name", list[i].name);
        ini.setString("servers", prefix + "address", list[i].address);
        ini.setString("servers", prefix + "title", list[i].title);
        ini.setBytes("servers", prefix + "thumbnail", list[i].thumbnail);
        ini.setStringList("servers", prefix + "clients", list[i].clients);
    }
    ini.save();
}

std::string publicList() {
    return Util::trim(loadIni().getString("launcher", "serverList", "https://list.openkogama.org"));
}

void setPublicList(const std::string &url) {
    auto ini = loadIni();
    ini.setString("launcher", "serverList", url);
    ini.save();
}

bool publicView() { return loadIni().getBool("launcher", "publicServers", true); }
void setPublicView(bool on) {
    auto ini = loadIni();
    ini.setBool("launcher", "publicServers", on);
    ini.save();
}

std::string currentServer() { return loadIni().getString("launcher", "server"); }
void setCurrentServer(const std::string &address) {
    auto ini = loadIni();
    ini.setString("launcher", "server", address);
    ini.save();
}

bool rulesSeen(const std::string &address, const std::vector<std::string> &rules) {
    std::string key = Util::sha256Hex(address);
    std::string digest = Util::sha256Hex(Util::join(rules, "\n"));
    return loadIni().getString("seenRules", key) == digest;
}

void setRulesSeen(const std::string &address, const std::vector<std::string> &rules) {
    auto ini = loadIni();
    ini.setString("seenRules", Util::sha256Hex(address), Util::sha256Hex(Util::join(rules, "\n")));
    ini.save();
}

std::string lastInstance() { return loadIni().getString("launcher", "lastInstance"); }
void setLastInstance(const std::string &path) {
    auto ini = loadIni();
    ini.setString("launcher", "lastInstance", path);
    ini.save();
}

std::string nickname() { return loadIni().getString("player", "nickname"); }
void setNickname(const std::string &name) {
    auto ini = loadIni();
    ini.setString("player", "nickname", name);
    ini.save();
}

std::string accountsUrl() {
    std::string u = Util::trim(loadIni().getString("account", "url", "https://accounts.openkogama.org"));
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

std::string accountsSite() {
    return Util::trim(loadIni().getString("account", "site", "https://openkogama.org/account/"));
}

std::string eventUrl() {
    return Util::trim(loadIni().getString("event", "url", accountsUrl() + "/event"));
}

std::string accountVerifier() { return loadIni().getString("account", "verifier"); }
void setAccountVerifier(const std::string &verifier) {
    auto ini = loadIni();
    if (verifier.empty()) ini.remove("account", "verifier");
    else ini.setString("account", "verifier", verifier);
    ini.save();
}

std::string accountName() { return loadIni().getString("account", "name"); }
std::string accountToken() { return loadIni().getBytes("account", "token"); }

void setAccount(const std::string &name, const std::string &token) {
    auto ini = loadIni();
    ini.setString("account", "name", name);
    ini.setBytes("account", "token", token);
    ini.save();
}

void forgetAccount() {
    auto ini = loadIni();
    ini.remove("account", "name");
    ini.remove("account", "token");
    ini.save();
}

std::string rendezvous() { return Util::trim(loadIni().getString("p2p", "rendezvous")); }

std::string publicSecret() {
    auto ini = loadIni();
    std::string s = ini.getString("p2p", "secret");
    if (static_cast<int>(s.size()) < Tunnel::SecretLength) {
        s = Tunnel::newSecret();
        ini.setString("p2p", "secret", s);
        ini.save();
    }
    return s;
}

std::string newPublicSecret() {
    auto ini = loadIni();
    std::string s = Tunnel::newSecret();
    ini.setString("p2p", "secret", s);
    ini.save();
    return s;
}

int hostWorld() { return loadIni().getInt("p2p", "world", 0); }
void setHostWorld(int world) {
    auto ini = loadIni();
    ini.setInt("p2p", "world", world);
    ini.save();
}

bool consoleOnLaunch() { return loadIni().getBool("console", "showOnLaunch", false); }
void setConsoleOnLaunch(bool on) {
    auto ini = loadIni();
    ini.setBool("console", "showOnLaunch", on);
    ini.save();
}

bool consoleOnCrash() { return loadIni().getBool("console", "showOnCrash", true); }
void setConsoleOnCrash(bool on) {
    auto ini = loadIni();
    ini.setBool("console", "showOnCrash", on);
    ini.save();
}

bool discordPresence() { return loadIni().getBool("discord", "presence", true); }
void setDiscordPresence(bool on) {
    auto ini = loadIni();
    ini.setBool("discord", "presence", on);
    ini.save();
}

bool clientPatch(const std::string &id) { return loadIni().getBool("clientPatches", id, true); }
void setClientPatch(const std::string &id, bool on) {
    auto ini = loadIni();
    ini.setBool("clientPatches", id, on);
    ini.save();
}

std::string language() { return loadIni().getString("General", "language"); }
void setLanguage(const std::string &code) {
    auto ini = loadIni();
    ini.setString("General", "language", code);
    ini.save();
}

std::string style() { return loadIni().getString("General", "style"); }
void setStyle(const std::string &s) {
    auto ini = loadIni();
    ini.setString("General", "style", s);
    ini.save();
}

std::string theme() { return loadIni().getString("General", "theme"); }
void setTheme(const std::string &theme) {
    auto ini = loadIni();
    ini.setString("General", "theme", theme);
    ini.save();
}

bool askMapClientVersion() { return loadIni().getBool("archive", "askMapClientVersion", true); }
void setAskMapClientVersion(bool on) {
    auto ini = loadIni();
    ini.setBool("archive", "askMapClientVersion", on);
    ini.save();
}

std::string protonPath() { return loadIni().getString("runtime", "protonPath"); }
void setProtonPath(const std::string &path) {
    auto ini = loadIni();
    ini.setString("runtime", "protonPath", path);
    ini.save();
}

std::string worldPublishedDate(int worldId) {
    if (worldId <= 0) return {};
    return Util::trim(loadIni().getString("worldDates", std::to_string(worldId)));
}

void setWorldPublishedDate(int worldId, const std::string &published) {
    if (worldId <= 0) return;
    std::string trimmed = Util::trim(published);
    if (trimmed.empty()) return;
    auto ini = loadIni();
    ini.setString("worldDates", std::to_string(worldId), trimmed);
    ini.save();
}

void removeWorldPublishedDate(int worldId) {
    if (worldId <= 0) return;
    auto ini = loadIni();
    auto sit = ini.sections.find("worldDates");
    if (sit == ini.sections.end()) return;
    if (sit->second.erase(std::to_string(worldId)) > 0) {
        if (sit->second.empty()) ini.sections.erase(sit);
        ini.save();
    }
}

std::string lookupCachedArchiveMapDate(const std::string &worldName) {
    auto normalizeName = [](const std::string &s) {
        std::string out;
        out.reserve(s.size());
        bool prevSpace = true;
        for (unsigned char c : s) {
            if (std::isspace(c)) {
                if (!prevSpace) {
                    out.push_back(' ');
                    prevSpace = true;
                }
            } else {
                out.push_back(static_cast<char>(std::tolower(c)));
                prevSpace = false;
            }
        }
        if (!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    };

    std::string target = normalizeName(worldName);
    if (target.empty()) return {};

    std::string cacheDir = Paths::data() + "/cache/archive";
    if (!Util::dirExists(cacheDir)) return {};

    std::error_code ec;
    std::vector<std::string> files;
    for (const auto &entry : std::filesystem::directory_iterator(cacheDir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string fn = entry.path().filename().string();
        if (Util::startsWith(fn, "maps-") && Util::endsWith(fn, "-index.json")) {
            files.push_back(entry.path().string());
        }
    }
    std::sort(files.begin(), files.end());

    std::string fallbackDate;
    for (const auto &file : files) {
        bool ok = false;
        std::string raw = Util::readFile(file, &ok);
        if (!ok || raw.empty()) continue;
        auto doc = nlohmann::json::parse(raw, nullptr, false);
        if (!doc.is_object() || !doc.contains("fields") || !doc["fields"].is_array() ||
            !doc.contains("rows") || !doc["rows"].is_array()) {
            continue;
        }
        int nameIdx = -1;
        int pubIdx = -1;
        const auto &fields = doc["fields"];
        for (size_t i = 0; i < fields.size(); ++i) {
            if (!fields[i].is_string()) continue;
            std::string f = fields[i].get<std::string>();
            if (f == "name") nameIdx = static_cast<int>(i);
            else if (f == "published") pubIdx = static_cast<int>(i);
        }
        if (nameIdx < 0 || pubIdx < 0) continue;

        size_t need = static_cast<size_t>(std::max(nameIdx, pubIdx)) + 1;
        for (const auto &row : doc["rows"]) {
            if (!row.is_array() || row.size() < need) continue;
            if (!row[static_cast<size_t>(nameIdx)].is_string() || !row[static_cast<size_t>(pubIdx)].is_string()) {
                continue;
            }
            std::string pub = Util::trim(row[static_cast<size_t>(pubIdx)].get<std::string>());
            if (pub.empty()) continue;
            std::string rowName = row[static_cast<size_t>(nameIdx)].get<std::string>();
            if (rowName == worldName) return pub;
            if (fallbackDate.empty() && normalizeName(rowName) == target) {
                fallbackDate = pub;
            }
        }
    }
    return fallbackDate;
}

} // namespace Settings
