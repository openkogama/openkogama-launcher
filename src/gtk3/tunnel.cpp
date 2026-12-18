#include "tunnel.h"
#include "gameruntime.h"
#include "paths.h"
#include "settings.h"
#include "core/util.h"

#include <unistd.h>

namespace {

constexpr std::string_view CodeLetters = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
constexpr std::string_view SecretChars = "abcdefghijklmnopqrstuvwxyz0123456789";

} // namespace

Tunnel::Tunnel(std::vector<std::string> modeArgs) : m_modeArgs(std::move(modeArgs)) {}

std::shared_ptr<Tunnel> Tunnel::host(const std::string &secret, const std::string &info, bool listed) {
    std::vector<std::string> args = {
        "host",
        "--secret", secret,
        "--info", info,
        "--http", std::to_string(LocalHttpPort),
        "--photon", std::to_string(LocalPhotonPort),
    };
    if (listed) args.push_back("--public");
    auto t = std::shared_ptr<Tunnel>(new Tunnel(std::move(args)));
    t->startAsync();
    return t;
}

std::shared_ptr<Tunnel> Tunnel::join(const std::string &code) {
    auto t = std::shared_ptr<Tunnel>(new Tunnel({"join", code}));
    t->startAsync();
    return t;
}

std::shared_ptr<Tunnel> Tunnel::find(const std::string &code) {
    auto t = std::shared_ptr<Tunnel>(new Tunnel({"find", code}));
    t->startAsync();
    return t;
}

void Tunnel::startAsync() {
    auto weak = weak_from_this();
    Util::postToMain([weak]() {
        if (auto self = weak.lock()) {
            if (!self->m_stopped) self->startNow();
        }
    });
}

void Tunnel::startNow() {
    std::string program = GameRuntime::serverProgram();
    std::vector<std::string> args;
    args.push_back("tunnel");
    args.insert(args.end(), m_modeArgs.begin(), m_modeArgs.end());
    args.push_back("--parent");
    args.push_back(std::to_string(getpid()));
    std::string rv = Settings::rendezvous();
    if (!rv.empty()) {
        args.push_back("--rendezvous");
        args.push_back(rv);
    }

    m_process = std::make_shared<ChildProcess>();
    m_process->setProgram(program);
    m_process->setArguments(args);
    m_process->setWorkingDirectory(Paths::serverData());
    GameRuntime::prepare(m_process.get());

    auto weak = weak_from_this();
    m_process->onStdout = [weak](const std::string &chunk) {
        auto self = weak.lock();
        if (!self || self->m_ended) return;
        self->m_buffer.append(chunk);
        size_t pos = 0;
        while ((pos = self->m_buffer.find('\n')) != std::string::npos) {
            std::string line = Util::trim(self->m_buffer.substr(0, pos));
            self->m_buffer.erase(0, pos + 1);
            if (line.empty()) continue;
            size_t sp = line.find(' ');
            std::string word = (sp == std::string::npos) ? line : line.substr(0, sp);
            std::string rest = (sp == std::string::npos) ? "" : Util::trim(line.substr(sp + 1));
            if (self->onSaid) self->onSaid(word, rest);
        }
    };

    m_process->onFinished = [weak](int, bool) {
        if (auto self = weak.lock()) self->finish();
    };

    if (!m_process->start()) {
        if (onSaid) onSaid("error", "Could not start " + program);
        finish();
    }
}

void Tunnel::finish() {
    if (m_ended) return;
    m_ended = true;
    auto cb = onEnded;
    if (cb) cb();
}

void Tunnel::stop() {
    m_stopped = true;
    if (m_process && m_process->isRunning()) {
        m_process->kill();
    }
    finish();
}

bool Tunnel::isRunning() const {
    return m_process && m_process->isRunning();
}

std::string Tunnel::newSecret() {
    std::string rnd = Util::randomBytes(SecretLength);
    std::string out;
    out.reserve(SecretLength);
    for (unsigned char b : rnd) {
        out.push_back(SecretChars[b % SecretChars.size()]);
    }
    return out;
}

std::string Tunnel::normalize(const std::string &text) {
    std::string up = Util::toUpper(Util::trim(text));
    std::string out;
    for (char c : up) {
        if (c == '-' || c == ' ') continue;
        if (CodeLetters.find(c) == std::string_view::npos) return {};
        out.push_back(c);
    }
    if (static_cast<int>(out.size()) != CodeLength) return {};
    return out;
}

bool Tunnel::isAddress(const std::string &address) {
    return Util::startsWith(address, "p2p:") && !normalize(address.substr(4)).empty();
}

std::string Tunnel::address(const std::string &code) {
    return "p2p:" + code;
}

std::string Tunnel::code(const std::string &address) {
    if (!Util::startsWith(address, "p2p:")) return {};
    return normalize(address.substr(4));
}

std::string Tunnel::display(const std::string &code) {
    if (code.size() <= 3) return code;
    return code.substr(0, 3) + "-" + code.substr(3);
}

std::vector<std::string> Tunnel::clients(const nlohmann::json &info) {
    std::vector<std::string> out;
    if (!info.is_object()) return out;
    if (info.contains("clients") && info["clients"].is_array()) {
        for (const auto &v : info["clients"]) {
            if (!v.is_string()) continue;
            std::string s = Util::trim(v.get<std::string>());
            if (s.size() > 64) s = Util::utf8Truncate(s, 64);
            if (!s.empty()) out.push_back(s);
        }
        return out;
    }
    if (!info.contains("clients") && info.contains("version") && info["version"].is_string()) {
        std::string v = Util::trim(info["version"].get<std::string>());
        if (v.size() > 64) v = Util::utf8Truncate(v, 64);
        if (!v.empty()) out.push_back(v);
    }
    return out;
}
