#include "discordpresence.h"
#include "settings.h"
#include "core/util.h"
#include "core/jsonutil.h"

#include <glib-unix.h>
#include <nlohmann/json.hpp>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr const char *ApplicationId = "1560605777717108816";
constexpr const char *WebsiteUrl = "https://openkogama.org";
constexpr int PipeCount = 10;
constexpr int ConnectTimeoutMs = 200;
constexpr size_t HeaderSize = 8;
constexpr size_t TextLimit = 128;

enum Opcode : uint32_t {
    Handshake = 0,
    Frame = 1,
    Close = 2,
    Ping = 3,
    Pong = 4,
};

struct GameEntry {
    std::weak_ptr<ChildProcess> client;
    std::string details;
    std::string state;
    int64_t startedSec = 0;
    std::string joinAddress;
};

std::vector<GameEntry> g_games;
int g_fd = -1;
unsigned int g_watch = 0;
bool g_ready = false;
int g_nonce = 1;
std::string g_rxBuf;

void closePipe() {
    if (g_watch) {
        g_source_remove(g_watch);
        g_watch = 0;
    }
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
    g_ready = false;
    g_rxBuf.clear();
}

void writeFrame(uint32_t opcode, const std::string &payload) {
    if (g_fd < 0) return;
    uint32_t len = static_cast<uint32_t>(payload.size());
    uint8_t header[HeaderSize];
    header[0] = static_cast<uint8_t>(opcode & 0xFF);
    header[1] = static_cast<uint8_t>((opcode >> 8) & 0xFF);
    header[2] = static_cast<uint8_t>((opcode >> 16) & 0xFF);
    header[3] = static_cast<uint8_t>((opcode >> 24) & 0xFF);
    header[4] = static_cast<uint8_t>(len & 0xFF);
    header[5] = static_cast<uint8_t>((len >> 8) & 0xFF);
    header[6] = static_cast<uint8_t>((len >> 16) & 0xFF);
    header[7] = static_cast<uint8_t>((len >> 24) & 0xFF);

    std::string frame;
    frame.reserve(HeaderSize + payload.size());
    frame.append(reinterpret_cast<const char *>(header), HeaderSize);
    frame.append(payload);

    size_t sent = 0;
    while (sent < frame.size()) {
        ssize_t n = write(g_fd, frame.data() + sent, frame.size() - sent);
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            pollfd pfd{g_fd, POLLOUT, 0};
            if (poll(&pfd, 1, 200) <= 0) { closePipe(); return; }
        } else {
            closePipe();
            return;
        }
    }
}

void sendActivity() {
    if (!g_ready || g_fd < 0 || g_games.empty()) return;
    const GameEntry &game = g_games.back();

    nlohmann::json buttons = nlohmann::json::array();
    if (!game.joinAddress.empty()) {
        buttons.push_back({
            {"label", "Join this server"},
            {"url", std::string("https://openkogama.org/join/?server=") + Util::urlEncode(game.joinAddress)},
        });
    } else {
        buttons.push_back({
            {"label", "Play OpenKogama"},
            {"url", WebsiteUrl},
        });
    }

    nlohmann::json activity = {
        {"details", Util::utf8Truncate(game.details, TextLimit)},
        {"state", Util::utf8Truncate(game.state, TextLimit)},
        {"timestamps", {{"start", game.startedSec}}},
        {"assets", {{"large_image", "logo"}, {"large_text", "OpenKogama"}}},
        {"buttons", buttons},
    };
    nlohmann::json msg = {
        {"cmd", "SET_ACTIVITY"},
        {"args", {{"pid", static_cast<int>(getpid())}, {"activity", activity}}},
        {"nonce", std::to_string(g_nonce++)},
    };
    writeFrame(Frame, msg.dump());
}

void processRx() {
    while (g_rxBuf.size() >= HeaderSize) {
        const auto *h = reinterpret_cast<const uint8_t *>(g_rxBuf.data());
        uint32_t op = static_cast<uint32_t>(h[0]) | (static_cast<uint32_t>(h[1]) << 8) |
                      (static_cast<uint32_t>(h[2]) << 16) | (static_cast<uint32_t>(h[3]) << 24);
        uint32_t len = static_cast<uint32_t>(h[4]) | (static_cast<uint32_t>(h[5]) << 8) |
                       (static_cast<uint32_t>(h[6]) << 16) | (static_cast<uint32_t>(h[7]) << 24);
        if (len > 1024 * 1024) {
            closePipe();
            return;
        }
        if (g_rxBuf.size() < HeaderSize + len) return;
        std::string payload = g_rxBuf.substr(HeaderSize, len);
        g_rxBuf.erase(0, HeaderSize + len);

        if (op == Ping) {
            writeFrame(Pong, payload);
        } else if (op == Close) {
            closePipe();
            return;
        } else if (op == Frame) {
            auto parsed = nlohmann::json::parse(payload, nullptr, false);
            if (parsed.is_object() && JsonUtil::get(parsed, "evt", "") == "READY") {
                g_ready = true;
                sendActivity();
            }
        }
    }
}

bool tryConnectUnix(const std::string &path) {
    if (path.size() >= sizeof(sockaddr_un::sun_path)) return false;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);

    int r = connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr));
    if (r != 0) {
        if (errno != EINPROGRESS && errno != EAGAIN) {
            close(fd);
            return false;
        }
        pollfd pfd{fd, POLLOUT, 0};
        if (poll(&pfd, 1, ConnectTimeoutMs) <= 0) {
            close(fd);
            return false;
        }
        int err = 0;
        socklen_t len = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
            close(fd);
            return false;
        }
    }
    g_fd = fd;
    return true;
}

void openPipe() {
    closePipe();
    std::string runtime = Util::envOr("XDG_RUNTIME_DIR");
    if (runtime.empty()) runtime = Util::envOr("TMPDIR", "/tmp");

    std::vector<std::string> prefixes = {
        runtime,
        runtime + "/app/com.discordapp.Discord",
        runtime + "/snap.discord",
    };

    bool connected = false;
    for (const auto &prefix : prefixes) {
        for (int i = 0; i < PipeCount; ++i) {
            if (tryConnectUnix(prefix + "/discord-ipc-" + std::to_string(i))) {
                connected = true;
                break;
            }
        }
        if (connected) break;
    }
    if (!connected) return;

    g_watch = g_unix_fd_add(
        g_fd, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR),
        [](gint fd, GIOCondition cond, gpointer) -> gboolean {
            char buf[4096];
            for (;;) {
                ssize_t n = read(fd, buf, sizeof(buf));
                if (n > 0) {
                    g_rxBuf.append(buf, static_cast<size_t>(n));
                } else if (n == 0) {
                    closePipe();
                    return G_SOURCE_REMOVE;
                } else {
                    if (errno != EAGAIN && errno != EWOULDBLOCK) {
                        closePipe();
                        return G_SOURCE_REMOVE;
                    }
                    break;
                }
            }
            processRx();
            if (cond & (G_IO_HUP | G_IO_ERR)) {
                closePipe();
                return G_SOURCE_REMOVE;
            }
            return G_SOURCE_CONTINUE;
        },
        nullptr);

    nlohmann::json hs = {{"v", 1}, {"client_id", ApplicationId}};
    writeFrame(Handshake, hs.dump());
}

void pruneGames() {
    for (auto it = g_games.begin(); it != g_games.end();) {
        auto sp = it->client.lock();
        if (!sp || !sp->isRunning()) {
            it = g_games.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace

namespace DiscordPresence {

void show(const std::shared_ptr<ChildProcess> &client, const std::string &details, const std::string &state) {
    if (!client) return;
    g_games.push_back({client, details, state, Util::nowSec(), ""});
    auto prevFinished = client->onFinished;
    client->onFinished = [prevFinished](int code, bool crashed) {
        if (prevFinished) prevFinished(code, crashed);
        DiscordPresence::refresh();
    };
    refresh();
}

void join(const std::shared_ptr<ChildProcess> &client, const std::string &address, const std::string &title) {
    if (!client) return;
    for (auto &g : g_games) {
        if (g.client.lock() == client) {
            g.joinAddress = address;
            if (!title.empty()) g.details = "Playing " + title;
            break;
        }
    }
    refresh();
}

void refresh() {
    pruneGames();
    if (g_games.empty() || !Settings::discordPresence()) {
        closePipe();
        return;
    }
    if (g_fd >= 0) {
        if (g_ready) sendActivity();
    } else {
        openPipe();
    }
}

} // namespace DiscordPresence
