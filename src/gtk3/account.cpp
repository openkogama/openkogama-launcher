#include "account.h"
#include "paths.h"
#include "settings.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/util.h"

#include <glib.h>

#include <unistd.h>
#include <unordered_map>

namespace {

constexpr int TimeoutMs = 8000;
constexpr int Unauthorized = 401;
constexpr size_t VerifierBytes = 32;

int g_nextListenerId = 1;
std::unordered_map<int, std::function<void()>> g_listeners;

void emitChanged() {
    auto copy = g_listeners;
    for (const auto &[_, cb] : copy) {
        if (cb) cb();
    }
}

std::string tokenPath() {
    return Paths::data() + "/account.token";
}

std::string loadToken() {
    bool ok = false;
    std::string raw = Util::readFile(tokenPath(), &ok);
    return ok ? raw : std::string{};
}

void storeAccount(const std::string &userName, const std::string &session) {
    Settings::setAccount(userName, {});
    Util::ensureDir(Paths::data());
    Util::writeFileAtomic(tokenPath(), session, 0600);
}

void forget() {
    Settings::forgetAccount();
    unlink(tokenPath().c_str());
    emitChanged();
}

Account::Reply postJson(const std::string &path, const nlohmann::json &payload) {
    GtkUtil::WaitCursor wait;
    HttpRequest req;
    req.method = "POST";
    req.url = Settings::accountsUrl() + path;
    req.contentType = "application/json";
    req.body = payload.dump();
    req.timeoutMs = TimeoutMs;
    req.followRedirects = false;

    HttpResponse res = Http::syncUi(req);
    Account::Reply reply;
    reply.status = res.status;
    if (!res.body.empty()) {
        auto parsed = nlohmann::json::parse(res.body, nullptr, false);
        if (parsed.is_object()) reply.body = std::move(parsed);
    }
    return reply;
}

} // namespace

std::string Account::Reply::error() const {
    if (status == 0) {
        return I18n::tr("Account", "Could not reach OpenKogama accounts, check your connection.");
    }
    std::string msg;
    if (body.is_object() && body.contains("error") && body["error"].is_string()) {
        msg = Util::trim(body["error"].get<std::string>());
    }
    if (msg.empty()) {
        return I18n::fmt(
            I18n::tr("Account", "OpenKogama accounts answered with error %1, try again later."),
            std::to_string(status));
    }
    // Uppercase first UTF-8 character and append period
    const char *firstEnd = g_utf8_next_char(msg.c_str());
    std::string head = Util::toUpper(std::string_view(msg.data(), static_cast<size_t>(firstEnd - msg.c_str())));
    std::string tail = msg.substr(static_cast<size_t>(firstEnd - msg.c_str()));
    return head + tail + ".";
}

namespace Account {

int addChangedListener(std::function<void()> cb) {
    int id = g_nextListenerId++;
    g_listeners[id] = std::move(cb);
    return id;
}

void removeChangedListener(int id) {
    g_listeners.erase(id);
}

std::string name() {
    if (loadToken().empty()) return {};
    return Settings::accountName();
}

std::string signInPage() {
    std::string verifier = Util::base64UrlEncode(Util::randomBytes(VerifierBytes));
    Settings::setAccountVerifier(verifier);

    GChecksum *cs = g_checksum_new(G_CHECKSUM_SHA256);
    g_checksum_update(cs, reinterpret_cast<const guchar *>(verifier.data()), static_cast<gssize>(verifier.size()));
    gsize digestLen = g_checksum_type_get_length(G_CHECKSUM_SHA256);
    std::string rawDigest(digestLen, '\0');
    g_checksum_get_digest(cs, reinterpret_cast<guint8 *>(rawDigest.data()), &digestLen);
    g_checksum_free(cs);

    std::string challenge = Util::base64UrlEncode(rawDigest);
    std::string site = Settings::accountsSite();
    char sep = (site.find('?') == std::string::npos) ? '?' : '&';
    return site + sep + "launcher=" + Util::urlEncode(challenge);
}

Reply finishSignIn(const std::string &code) {
    std::string verifier = Settings::accountVerifier();
    if (verifier.empty()) {
        return {Unauthorized, {{"error", "start signing in from the launcher"}}};
    }
    Reply reply = postJson("/launcher/token", {{"code", code}, {"verifier", verifier}});
    if (reply.ok() && reply.body.contains("token") && reply.body["token"].is_string()) {
        std::string tok = reply.body["token"].get<std::string>();
        std::string user = JsonUtil::get(reply.body, "name", std::string{});
        if (!tok.empty()) {
            Settings::setAccountVerifier({});
            storeAccount(user, tok);
            emitChanged();
        }
    }
    return reply;
}

Reply ticket(const std::string &server) {
    std::string tok = loadToken();
    Reply reply = postJson("/ticket", {{"token", tok}, {"server", server}});
    if (reply.status == Unauthorized) {
        forget();
    }
    return reply;
}

void signOut() {
    std::string tok = loadToken();
    forget();
    if (!tok.empty()) {
        postJson("/logout", {{"token", tok}});
    }
}

std::string authHeader() {
    return "Bearer " + loadToken();
}

void expired() {
    forget();
}

} // namespace Account
