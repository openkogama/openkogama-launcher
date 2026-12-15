#include "serverfeatures.h"
#include "core/http.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <unordered_map>

namespace {

constexpr size_t MaxRules = 10;
constexpr size_t MaxRuleLength = 200;

std::unordered_map<std::string, int> g_udpPorts;
std::unordered_map<std::string, std::string> g_addresses;

std::optional<nlohmann::json> getJson(const std::string &url, int timeoutMs) {
    HttpRequest req;
    req.method = "GET";
    req.url = url;
    req.timeoutMs = timeoutMs;
    req.followRedirects = false;
    HttpResponse res = Http::sync(req);
    if (!res.ok()) return std::nullopt;
    auto parsed = nlohmann::json::parse(res.body, nullptr, false);
    if (!parsed.is_object()) return std::nullopt;
    return parsed;
}

} // namespace

namespace ServerFeatures {

std::optional<std::vector<std::string>> fetch(const std::string &serverUrl, int timeoutMs) {
    auto body = getJson(serverUrl + "/api/server", timeoutMs);
    if (!body) return std::nullopt;

    if (body->contains("udp") && (*body)["udp"].is_number_integer()) {
        int port = (*body)["udp"].get<int>();
        if (port > 0) g_udpPorts[serverUrl] = port;
    }
    if (body->contains("url") && (*body)["url"].is_string()) {
        g_addresses[serverUrl] = (*body)["url"].get<std::string>();
    } else {
        g_addresses[serverUrl] = "";
    }

    if (!body->contains("features") || !(*body)["features"].is_array()) {
        return std::nullopt;
    }
    std::vector<std::string> list;
    for (const auto &v : (*body)["features"]) {
        if (v.is_string()) list.push_back(v.get<std::string>());
    }
    return list;
}

std::vector<std::string> rules(const std::string &serverUrl, int timeoutMs) {
    std::vector<std::string> out;
    auto body = getJson(serverUrl + "/api/server/rules", timeoutMs);
    if (!body || !body->contains("rules") || !(*body)["rules"].is_array()) return out;
    for (const auto &v : (*body)["rules"]) {
        if (!v.is_string()) continue;
        std::string line = Util::utf8Truncate(Util::simplified(v.get<std::string>()), MaxRuleLength);
        if (line.empty()) continue;
        out.push_back(std::move(line));
        if (out.size() >= MaxRules) break;
    }
    return out;
}

bool starting(const std::string &serverUrl, int timeoutMs) {
    auto body = getJson(serverUrl + "/api/server", timeoutMs);
    if (!body) return false;
    return body->value("starting", false);
}

std::string address(const std::string &serverUrl) {
    auto it = g_addresses.find(serverUrl);
    return it == g_addresses.end() ? std::string{} : it->second;
}

int udpPort(const std::string &serverUrl) {
    auto it = g_udpPorts.find(serverUrl);
    return it == g_udpPorts.end() ? 0 : it->second;
}

bool allows(const std::optional<std::vector<std::string>> &features, const std::string &feature) {
    if (!features) return true;
    return std::find(features->begin(), features->end(), feature) != features->end();
}

} // namespace ServerFeatures
