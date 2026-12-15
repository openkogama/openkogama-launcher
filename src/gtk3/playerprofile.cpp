#include "playerprofile.h"
#include "paths.h"
#include "serverfeatures.h"
#include "core/gtkutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <unistd.h>

namespace {

constexpr int SendTimeoutMs = 60000;
constexpr int FetchTimeoutMs = 5000;
constexpr int ExportTimeoutMs = 3000;
constexpr int Accepted = 200;
constexpr int Rejected = 400;
constexpr int Missing = 404;

std::string profileFile(const std::string &name) {
    return Paths::data() + "/profile/" + name + ".json";
}

nlohmann::json readProfile(const std::string &name) {
    bool ok = false;
    std::string raw = Util::readFile(profileFile(name), &ok);
    if (!ok || raw.empty()) return nullptr;
    auto parsed = nlohmann::json::parse(raw, nullptr, false);
    return parsed.is_object() ? parsed : nlohmann::json(nullptr);
}

void writeProfile(const std::string &name, const nlohmann::json &value) {
    std::string path = profileFile(name);
    if (!value.is_object()) {
        unlink(path.c_str());
        return;
    }
    Util::writeFileAtomic(path, value.dump(2));
}

} // namespace

namespace PlayerProfile {

std::string send(const std::string &url, const std::string &key, bool everything,
                 const std::optional<std::vector<std::string>> &features) {
    if (!ServerFeatures::allows(features, "player")) {
        return everything ? I18n::tr("PlayerProfile", "this server cannot take your avatar and models") : std::string{};
    }

    nlohmann::json pkg = nlohmann::json::object();
    pkg["settings"] = readProfile("settings");

    if (everything) {
        HttpRequest expReq;
        expReq.method = "GET";
        expReq.url = LocalServerUrl + "/api/profile/export";
        expReq.timeoutMs = ExportTimeoutMs;
        expReq.followRedirects = false;
        HttpResponse expRes = Http::syncUi(expReq);
        if (expRes.ok()) {
            auto parsed = nlohmann::json::parse(expRes.body, nullptr, false);
            if (parsed.is_object()) {
                if (parsed.contains("avatar")) writeProfile("avatar", parsed["avatar"]);
                if (parsed.contains("inventory")) writeProfile("inventory", parsed["inventory"]);
            }
        }
        pkg["avatar"] = readProfile("avatar");
        pkg["inventory"] = readProfile("inventory");
    }

    bool hasAny = false;
    for (auto &[k, v] : pkg.items()) {
        if (v.is_object()) { hasAny = true; break; }
    }
    if (!hasAny) return {};

    std::string jsonBody = pkg.dump();
    GtkUtil::WaitCursor wait;

    auto postBody = [&](const std::string &payload, bool compressed) -> int {
        HttpRequest req;
        req.method = "POST";
        req.url = url + "/api/player?key=" + Util::urlEncode(key);
        req.contentType = "application/json";
        req.body = payload;
        req.timeoutMs = SendTimeoutMs;
        req.followRedirects = false;
        if (compressed) req.headers["Content-Encoding"] = "deflate";
        return Http::syncUi(req).status;
    };

    bool useDeflate = ServerFeatures::allows(features, "player-deflate");
    int status = 0;
    if (useDeflate) {
        std::string compressed = Util::zlibCompress(jsonBody, 9);
        if (!compressed.empty()) {
            status = postBody(compressed, true);
            if (status == Rejected) {
                status = postBody(jsonBody, false);
            }
        } else {
            status = postBody(jsonBody, false);
        }
    } else {
        status = postBody(jsonBody, false);
    }

    if (!everything) return {};

    int models = 0;
    if (pkg.contains("inventory") && pkg["inventory"].is_object() &&
        pkg["inventory"].contains("items") && pkg["inventory"]["items"].is_array()) {
        models = static_cast<int>(pkg["inventory"]["items"].size());
    }

    if (status == Accepted) {
        return I18n::trn("PlayerProfile", "your avatar and %n model(s) went to the server", models);
    }
    if (status == Missing) {
        return I18n::tr("PlayerProfile", "this server is too old to take your avatar and models");
    }
    if (status == 0) {
        return I18n::tr("PlayerProfile", "your avatar and models did not reach the server in time");
    }
    return I18n::tr("PlayerProfile", "the server did not take your avatar and models");
}

void keep(const std::string &url, const std::string &key, bool local) {
    HttpRequest req;
    req.method = "GET";
    req.url = url + "/api/settings?key=" + Util::urlEncode(key);
    req.timeoutMs = FetchTimeoutMs;
    req.followRedirects = false;

    Http::async(std::move(req), [](HttpResponse res) {
        if (!res.ok()) return;
        auto parsed = nlohmann::json::parse(res.body, nullptr, false);
        if (parsed.is_object() && parsed.contains("Standalone") && parsed["Standalone"].is_object()) {
            writeProfile("settings", parsed);
        }
    });

    if (local) refresh();
}

void refresh() {
    HttpRequest req;
    req.method = "GET";
    req.url = LocalServerUrl + "/api/profile/export";
    req.timeoutMs = FetchTimeoutMs;
    req.followRedirects = false;

    Http::async(std::move(req), [](HttpResponse res) {
        if (!res.ok()) return;
        auto parsed = nlohmann::json::parse(res.body, nullptr, false);
        if (!parsed.is_object()) return;
        if (parsed.contains("avatar")) writeProfile("avatar", parsed["avatar"]);
        if (parsed.contains("inventory")) writeProfile("inventory", parsed["inventory"]);
    });
}

} // namespace PlayerProfile
