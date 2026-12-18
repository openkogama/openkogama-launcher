#include "archivebrowser.h"
#include "clientpatches.h"
#include "downloadmanager.h"
#include "gamelauncher.h"
#include "gameruntime.h"
#include "installdialog.h"
#include "languages.h"
#include "links.h"
#include "modelpreview.h"
#include "paths.h"
#include "pluginspage.h"
#include "serverconfigdialog.h"
#include "serverfeatures.h"
#include "serverspage.h"
#include "settings.h"
#include "sharebar.h"
#include "theme.h"
#include "tunnel.h"
#include "core/gtkutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/imageutil.h"
#include "core/jsonutil.h"
#include "core/util.h"

#include <arpa/inet.h>
#include <gtk/gtk.h>
#include <netinet/in.h>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failed = 0;

#define CHECK(cond)                                                                                   \
    do {                                                                                              \
        if (!(cond)) {                                                                                \
            std::cerr << "  FAIL [" << __func__ << ":" << __LINE__ << "] " #cond << std::endl;        \
            ++g_failed;                                                                               \
            return;                                                                                   \
        }                                                                                             \
    } while (0)

#define CHECK_EQ(a, b)                                                                                \
    do {                                                                                              \
        auto _a = (a);                                                                                \
        auto _b = (b);                                                                                \
        if (!(_a == _b)) {                                                                            \
            std::cerr << "  FAIL [" << __func__ << ":" << __LINE__ << "] " #a " != " #b << std::endl; \
            ++g_failed;                                                                               \
            return;                                                                                   \
        }                                                                                             \
    } while (0)

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 5000) {
    int64_t deadline = Util::nowMs() + timeoutMs;
    while (Util::nowMs() < deadline) {
        GtkUtil::processEvents();
        if (pred()) return true;
        usleep(10000);
    }
    GtkUtil::processEvents();
    return pred();
}

std::string makeRedPng8x8() {
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 8, 8);
    gdk_pixbuf_fill(pb, 0xFF0000FF);
    std::string png = ImageUtil::encodePng(pb);
    g_object_unref(pb);
    return png;
}

class MockServer {
public:
    std::string metadata = R"({"title":"A friend's server","thumbnail":"/api/server/thumbnail"})";
    int metadataStatus = 200;
    std::string image = makeRedPng8x8();
    int imageStatus = 200;
    std::string list = "[]";
    std::map<std::string, std::pair<int, std::string>> routes;
    std::vector<std::string> requests;
    std::mutex mu;

    MockServer() { start(); }
    ~MockServer() { stop(); }

    std::string url() const { return "http://127.0.0.1:" + std::to_string(m_port); }

    void start() {
        m_fd = socket(AF_INET, SOCK_STREAM, 0);
        int opt = 1;
        setsockopt(m_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        bind(m_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
        socklen_t len = sizeof(addr);
        getsockname(m_fd, reinterpret_cast<sockaddr *>(&addr), &len);
        m_port = ntohs(addr.sin_port);
        listen(m_fd, 32);
        m_running.store(true);
        m_thread = std::thread([this]() { loop(); });
    }

    void stop() {
        if (!m_running.exchange(false)) return;
        if (m_fd >= 0) {
            shutdown(m_fd, SHUT_RDWR);
            close(m_fd);
            m_fd = -1;
        }
        if (m_thread.joinable()) m_thread.join();
    }

    std::vector<std::string> recordedRequests() {
        std::lock_guard<std::mutex> lk(mu);
        return requests;
    }

private:
    void loop() {
        while (m_running.load()) {
            pollfd pfd{m_fd, POLLIN, 0};
            if (poll(&pfd, 1, 50) <= 0) continue;
            int cfd = accept(m_fd, nullptr, nullptr);
            if (cfd < 0) continue;
            handleClient(cfd);
            close(cfd);
        }
    }

    void handleClient(int cfd) {
        std::string req;
        char buf[4096];
        pollfd pfd{cfd, POLLIN, 0};
        while (poll(&pfd, 1, 200) > 0) {
            ssize_t n = read(cfd, buf, sizeof(buf));
            if (n <= 0) break;
            req.append(buf, static_cast<size_t>(n));
            if (req.find("\r\n\r\n") != std::string::npos) break;
        }
        auto sp1 = req.find(' ');
        auto sp2 = (sp1 != std::string::npos) ? req.find(' ', sp1 + 1) : std::string::npos;
        if (sp1 == std::string::npos || sp2 == std::string::npos) return;
        std::string path = req.substr(sp1 + 1, sp2 - sp1 - 1);

        int status = 404;
        std::string body;
        std::string ct = "application/json";
        {
            std::lock_guard<std::mutex> lk(mu);
            requests.push_back(path);
            if (auto it = routes.find(path); it != routes.end()) {
                status = it->second.first;
                body = it->second.second;
                ct = "application/octet-stream";
            } else if (path == "/api/server") {
                status = metadataStatus;
                body = metadata;
            } else if (path == "/api/server/thumbnail" || Util::startsWith(path, "/thumbnail?")) {
                status = imageStatus;
                body = image;
                ct = "image/png";
            } else if (path == "/ping") {
                status = 200;
                body = "{}";
            } else if (path == "/servers") {
                status = 200;
                body = list;
            } else if (path == "/playing") {
                status = 200;
                body = "{}";
            }
        }

        std::ostringstream resp;
        resp << "HTTP/1.1 " << status << (status == 200 ? " OK" : " Err") << "\r\n"
             << "Content-Type: " << ct << "\r\n"
             << "Content-Length: " << body.size() << "\r\n"
             << "Connection: close\r\n\r\n";
        std::string hdr = resp.str();
        ssize_t w1 = write(cfd, hdr.data(), hdr.size());
        (void)w1;
        if (!body.empty()) {
            ssize_t w2 = write(cfd, body.data(), body.size());
            (void)w2;
        }
    }

    int m_fd = -1;
    int m_port = 0;
    std::atomic<bool> m_running{false};
    std::thread m_thread;
};

void resetTestEnv() {
    Settings::setServers({});
    Settings::setCurrentServer({});
    Settings::setPublicView(false);
    Settings::setPublicList("http://127.0.0.1:9");
}

// --- 18 Test Cases ---

void test_metadataJoinAndOfflineCache() {
    resetTestEnv();
    MockServer srv;
    Settings::setServers({{"", srv.url(), "", "", {}}});

    ServersPage page;
    CHECK(waitUntil([&]() {
        return page.tileCount() == 1 && page.tile(0).title == "A friend's server" &&
               page.tile(0).subtitle == "Online";
    }));
    CHECK(waitUntil([&]() {
        auto list = Settings::servers();
        return !list.empty() && !list[0].thumbnail.empty();
    }));

    auto pb = ImageUtil::decodeAny(Settings::servers()[0].thumbnail);
    CHECK(pb != nullptr);
    CHECK_EQ(gdk_pixbuf_get_width(pb.get()), 400);
    CHECK_EQ(gdk_pixbuf_get_height(pb.get()), 160);

    CHECK(!page.joinEnabled());
    page.setCanJoin(true);
    CHECK(page.joinEnabled());

    std::string joined;
    page.onJoinRequested = [&](const std::string &addr) { joined = addr; };
    page.clickJoin();
    CHECK_EQ(joined, srv.url());

    srv.stop();
    ServersPage page2;
    CHECK(waitUntil([&]() {
        return page2.tileCount() == 1 && page2.tile(0).subtitle == "Offline";
    }));
    CHECK(!Settings::servers()[0].thumbnail.empty());
}

void test_rejectsOversizedImageAndTruncatesTitle() {
    resetTestEnv();
    MockServer srv;
    std::string longTitle(80, 'A');
    srv.metadata = nlohmann::json({{"title", longTitle}, {"thumbnail", "/api/server/thumbnail"}}).dump();
    srv.image = std::string(2 * 1024 * 1024 + 1, 'X');
    Settings::setServers({{"", srv.url(), "", "", {}}});

    ServersPage page;
    CHECK(waitUntil([&]() {
        return page.tileCount() == 1 && page.tile(0).subtitle == "Online";
    }));
    CHECK_EQ(page.tile(0).title, std::string(40, 'A'));
    CHECK(Settings::servers()[0].thumbnail.empty());
}

void test_rejectsInvalidImagesAndExternalThumbnailURLs() {
    resetTestEnv();
    MockServer srv;
    srv.image = "not an image";
    Settings::setServers({{"", srv.url(), "", "", {}}});

    ServersPage page;
    CHECK(waitUntil([&]() {
        return page.tileCount() == 1 && page.tile(0).subtitle == "Online" &&
               srv.recordedRequests().size() >= 2;
    }));
    CHECK(Settings::servers()[0].thumbnail.empty());

    {
        std::lock_guard<std::mutex> lk(srv.mu);
        srv.requests.clear();
        srv.metadata = R"({"title":"Safe","thumbnail":"https://example.com/image.png"})";
    }
    page.refresh();
    CHECK(waitUntil([&]() { return page.tileCount() == 1 && page.tile(0).title == "Safe"; }));
    auto reqs = srv.recordedRequests();
    CHECK_EQ(reqs.size(), size_t{1});
    CHECK_EQ(reqs[0], std::string("/api/server"));
}

void test_oldServerUsesOnlyPingFallback() {
    resetTestEnv();
    MockServer srv;
    srv.metadataStatus = 404;
    Settings::setServers({{"Old server", srv.url(), "", "", {}}});

    ServersPage page;
    CHECK(waitUntil([&]() {
        return page.tileCount() == 1 && page.tile(0).subtitle == "Online";
    }));
    CHECK_EQ(page.tile(0).title, std::string("Old server"));
    auto reqs = srv.recordedRequests();
    CHECK(reqs.size() == 2 && reqs[0] == "/api/server" && reqs[1] == "/ping");
}

void test_preservesUnicodeTitles() {
    resetTestEnv();
    MockServer srv;
    std::string emojis;
    for (int i = 0; i < 45; ++i) emojis += "\xF0\x9F\x98\x80"; // 😀
    srv.metadata = nlohmann::json({{"title", emojis}}).dump();
    Settings::setServers({{"", srv.url(), "", "", {}}});

    ServersPage page;
    CHECK(waitUntil([&]() {
        return page.tileCount() == 1 && page.tile(0).subtitle == "Online";
    }));
    std::string expected;
    for (int i = 0; i < 40; ++i) expected += "\xF0\x9F\x98\x80";
    CHECK_EQ(page.tile(0).title, expected);
}

void test_publicListShowsAndSavesServers() {
    resetTestEnv();
    MockServer listSrv;
    Settings::setPublicList(listSrv.url());
    Settings::setPublicView(true);

    listSrv.list = nlohmann::json::array({
        {{"address", "http://198.51.100.10:8080"}, {"title", "Public Arena"}, {"players", 3},
         {"thumbnail", true}, {"clients", {"3.5.20"}}},
        {{"address", "file:///etc/passwd"}, {"title", "Bad"}, {"players", 1}},
        {{"address", "p2p:abcdef"}, {"title", "Hosted"}, {"players", 1}},
    }).dump();

    ServersPage page;
    CHECK(waitUntil([&]() { return page.tileCount() == 2; }));
    CHECK(page.isPublic("http://198.51.100.10:8080"));
    CHECK_EQ(page.clientsOf("http://198.51.100.10:8080"), std::vector<std::string>({"3.5.20"}));
    CHECK(page.tile(0).subtitle.find("3 players") != std::string::npos);
    CHECK(page.tile(0).subtitle.find("3.5.20") != std::string::npos);
    CHECK(page.tile(1).subtitle.find("1 player") != std::string::npos);

    page.selectIndex(0);
    CHECK(page.canSaveSelected());
    page.saveSelectedToMyServers();
    CHECK(!page.canSaveSelected());
    CHECK_EQ(Settings::servers().size(), size_t{1});

    auto fakeGame = std::make_shared<ChildProcess>();
    fakeGame->setProgram("/bin/sleep");
    fakeGame->setArguments({"1"});
    CHECK(fakeGame->start());
    page.reportPlaying(fakeGame, "http://198.51.100.10:8080");
    CHECK(waitUntil([&]() {
        for (const auto &r : listSrv.recordedRequests()) {
            if (r == "/playing") return true;
        }
        return false;
    }));
    fakeGame->kill();
    fakeGame->waitForFinished(1000);

    page.setPublicTab(false);
    CHECK(!Settings::publicView());
}

void test_joinStartsGameWithServerSession() {
    resetTestEnv();
    std::string instDir = Paths::instances() + "/test-client";
    Util::ensureDir(instDir);
    Util::writeFileAtomic(instDir + "/instance.json",
                          R"({"name":"Test","version":"2015","unityVersion":"5.2"})");
    std::string exeName = "fake-client";
    std::string exePath = instDir + "/" + exeName;
    fs::copy_file(Util::executablePath(), exePath, fs::copy_options::overwrite_existing);
    chmod(exePath.c_str(), 0755);

    std::string capPath = instDir + "/launch-capture.json";
    unlink(capPath.c_str());

    auto proc = GameLauncher::start(instDir, exeName, LocalServerUrl, "play", 0, nullptr);
    CHECK(proc != nullptr);
    CHECK(waitUntil([&]() { return Util::fileExists(capPath); }, 3000));
    proc->waitForFinished(2000);

    bool ok = false;
    auto cap = nlohmann::json::parse(Util::readFile(capPath, &ok), nullptr, false);
    CHECK(ok && cap.is_object());
    std::string session = cap.value("session", "");
    CHECK(session.find(LocalServerUrl + "/session?mode=play") == 0);
    CHECK(session.find("client=2015") != std::string::npos);
    CHECK(session.find("unity=5.2") != std::string::npos);
    CHECK(session.find("key=") != std::string::npos);
}

void test_codeShowsHostedWorld() {
    resetTestEnv();
    CHECK_EQ(Tunnel::normalize("abc-def"), std::string("ABCDEF"));
    CHECK_EQ(Tunnel::display("ABCDEF"), std::string("ABC-DEF"));

    Util::ensureDir(Paths::server());
    std::string srvBin = GameRuntime::serverProgram();
    unlink(srvBin.c_str());
    fs::copy_file(Util::executablePath(), srvBin, fs::copy_options::overwrite_existing);
    chmod(srvBin.c_str(), 0755);

    Settings::setServers({{"", "p2p:abc-def", "", "", {}}});
    ServersPage page;
    CHECK(waitUntil([&]() {
        return page.tileCount() == 1 && page.tile(0).title == "Fake world (Ann)" &&
               page.tile(0).subtitle.find("Online") != std::string::npos &&
               page.tile(0).subtitle.find("3.5.20") != std::string::npos;
    }));
    CHECK_EQ(page.selectedAddressLabel(), std::string("ABC-DEF"));
    CHECK_EQ(Settings::servers()[0].clients, std::vector<std::string>({"3.5.20"}));
}

void test_hostingShowsCodeAndFriends() {
    resetTestEnv();
    Util::ensureDir(Paths::server());
    std::string srvBin = GameRuntime::serverProgram();
    unlink(srvBin.c_str());
    fs::copy_file(Util::executablePath(), srvBin, fs::copy_options::overwrite_existing);
    chmod(srvBin.c_str(), 0755);

    ShareBar bar;
    bar.share(4, "Fake world", "3.5.20");
    CHECK(waitUntil([&]() { return bar.codeText() == "ABCDEF" && bar.players() == 1; }));
    CHECK(bar.statusText().find("Code ABC-DEF") != std::string::npos);
    CHECK(bar.statusText().find("1 player joined") != std::string::npos);
    bar.clickStop();
    CHECK(!bar.isVisible());
    CHECK_EQ(bar.players(), 0);
}

void test_serverSettingsCheckTheJson() {
    resetTestEnv();
    unlink(ServerConfigDialog::filePath().c_str());

    ServerConfigDialog dlg(nullptr);
    dlg.setText("{\n  \"title\": \n}");
    CHECK(!dlg.save());
    CHECK(dlg.errorText().find("Line 2") != std::string::npos);

    dlg.setText(R"({"httpPort": 9000})");
    CHECK(!dlg.save());
    CHECK(dlg.errorText().find("httpPort") != std::string::npos);

    dlg.setText(R"({"title": "My Server", "clients": ["3.5.20"]})");
    CHECK(dlg.save());
    auto cur = ServerConfigDialog::current();
    CHECK_EQ(cur.value("title", ""), std::string("My Server"));

    ServerConfigDialog dlg2(nullptr);
    CHECK(dlg2.text().find("\"public\": false") != std::string::npos);
}

void test_archiveMapsBrowseFilterAndImport() {
    resetTestEnv();
    MockServer srv;
    std::string sha(64, 'a');
    srv.routes["/maps/v1/latest.json"] = {200, R"({"build":"b1","index":{"path":"index.json"},"images":{"path":"../../images/"},"details":{"path":"details/","perFile":1024}})"};
    srv.routes["/maps/v1/builds/b1/index.json"] = {200, R"({"fields":["id","site","name","author","plays","likes","published","format","size","image"],"rows":[[10,"www","Parkour City","alice",500,20,"2024-05-01","v1",1024,"img1"],[11,"br","War Arena","bob",100,5,"2023-03-01","v1",2048,"img2"]]})"};
    srv.routes["/maps/v1/builds/b1/details/000.json"] = {200, nlohmann::json({{"rows", {
        {10, "", "", {{1, "", 0, sha, 1024, {"https://openkogama.org/m10.bin"}}}},
        {11, "", "", {{1, "", 0, sha, 2048, {"https://openkogama.org/m11.bin"}}}},
    }}}).dump()};
    srv.routes["/maps/v1/images/img1.jpg"] = {200, srv.image};
    srv.routes["/maps/v1/images/img2.jpg"] = {200, srv.image};

    ArchiveBrowser browser(ArchiveBrowser::Maps);
    browser.setEndpoints(srv.url() + "/maps/v1/");
    browser.ensureLoaded();

    CHECK(waitUntil([&]() { return browser.tileCount() == 2; }));
    CHECK_EQ(browser.tile(0).title, std::string("Parkour City"));
    CHECK_EQ(browser.tile(1).title, std::string("War Arena"));

    auto years = browser.yearOptions();
    CHECK(std::find(years.begin(), years.end(), "2024") != years.end());

    browser.setFilterValue("www");
    CHECK_EQ(browser.tileCount(), size_t{1});
    browser.setFilterValue("");
    browser.setSearchText("bob");
    CHECK_EQ(browser.tileCount(), size_t{1});
    CHECK_EQ(browser.tile(0).title, std::string("War Arena"));

    ImportRequest captured;
    std::string capturedThumb;
    browser.onImportRequested = [&](const ImportRequest &r, const std::string &th) {
        captured = r;
        capturedThumb = th;
    };
    browser.selectIndex(0);
    browser.clickAdd();
    CHECK(waitUntil([&]() { return !captured.kind.empty(); }));
    CHECK_EQ(captured.kind, std::string("map"));
    CHECK_EQ(captured.name, std::string("War Arena"));
    CHECK_EQ(captured.published, std::string("2023-03-01"));
    CHECK_EQ(captured.sha256, sha);
    CHECK(!captured.urls.empty());
    CHECK(capturedThumb.find("img2.jpg") != std::string::npos);
}

void test_clientVersionMatchingByMapYear() {
    std::string json = R"({"versions":[
        {"id":"1","version":"","timestamp":1340000000,"urls":["https://x/1.zip"]},
        {"id":"2","version":"2.1.0","timestamp":1620000000,"urls":["https://x/2.zip"]},
        {"id":"3","version":"2.5.0","timestamp":1635000000,"urls":["https://x/3.zip"]},
        {"id":"4","version":"3.0.0","timestamp":1710000000,"urls":["https://x/4.zip"]}
    ]})";
    auto list = InstallDialog::parse(json);
    CHECK_EQ(list.size(), size_t{4});
    CHECK_EQ(InstallDialog::yearOf(list[2]), 2021);

    auto sameYear = InstallDialog::bestForDate(list, "2021-01-15");
    CHECK(sameYear && sameYear->version == "2.5.0");

    auto gapYear = InstallDialog::bestForDate(list, "2022-02-01");
    CHECK(gapYear && gapYear->version == "2.5.0");
}

void test_archiveAvatarsBrowseFilterAndImport() {
    resetTestEnv();
    MockServer srv;
    std::string cards(54 * 2, '\0');
    // Record 1: pack 0x1a (26), offset 100, length 250
    auto putU16 = [&](size_t off, uint16_t v) { cards[off] = v & 0xFF; cards[off + 1] = (v >> 8) & 0xFF; };
    auto putU32 = [&](size_t off, uint32_t v) {
        cards[off] = v & 0xFF; cards[off + 1] = (v >> 8) & 0xFF;
        cards[off + 2] = (v >> 16) & 0xFF; cards[off + 3] = (v >> 24) & 0xFF;
    };
    putU32(32, 5);
    putU32(36, 42);
    putU16(42, 0x001a);
    putU32(44, 100);
    putU32(48, 250);

    srv.routes["/avatars/v1/latest.json"] = {200, R"({"build":"a1","avatars":2,"cards":{"path":"cards/","record":54,"perFile":16384}})"};
    srv.routes["/avatars/v1/builds/a1/cards/000.bin"] = {200, cards};
    srv.routes["/avatars/meta.json"] = {200, R"({"build":"a1","rows":{"1":["Bot","robot","","",""],"2":["Bad","robot","","","mature"]}})"};

    ArchiveBrowser browser(ArchiveBrowser::Avatars);
    browser.setEndpoints(srv.url() + "/avatars/v1/", srv.url() + "/avatars/meta.json");
    browser.ensureLoaded();

    CHECK(waitUntil([&]() { return browser.tileCount() == 1; }));
    auto types = browser.filterOptions();
    CHECK(std::find(types.begin(), types.end(), "robot") != types.end());

    ImportRequest captured;
    browser.onImportRequested = [&](const ImportRequest &r, const std::string &) { captured = r; };
    browser.selectIndex(0);
    browser.clickAdd();
    CHECK_EQ(captured.kind, std::string("avatar"));
    CHECK_EQ(captured.offset, int64_t{100});
    CHECK_EQ(captured.length, int64_t{250});
    CHECK(!captured.urls.empty() && captured.urls[0].find("packs/01a.bin") != std::string::npos);
}

void test_archiveModelsMultiSelectAndImport() {
    resetTestEnv();
    MockServer srv;
    std::string cards(57 * 3, '\0');
    auto putU16 = [&](size_t off, uint16_t v) { cards[off] = v & 0xFF; cards[off + 1] = (v >> 8) & 0xFF; };
    auto putU32 = [&](size_t off, uint32_t v) {
        cards[off] = v & 0xFF; cards[off + 1] = (v >> 8) & 0xFF;
        cards[off + 2] = (v >> 16) & 0xFF; cards[off + 3] = (v >> 24) & 0xFF;
    };
    auto putF32 = [&](size_t off, float f) {
        uint32_t u = 0; std::memcpy(&u, &f, 4); putU32(off, u);
    };
    // Model 1: scale 0.25, offset 10, len 20
    putU32(32, 10); putU32(36, 50); putF32(40, 0.25f); putU16(45, 1); putU32(47, 10); putU32(51, 20);
    // Model 2: scale 0.5, offset 30, len 40
    putU32(57 + 32, 5); putU32(57 + 36, 80); putF32(57 + 40, 0.5f); putU16(57 + 45, 2); putU32(57 + 47, 30); putU32(57 + 51, 40);

    srv.routes["/models/v2/latest.json"] = {200, R"({"build":"m1","models":3,"cards":{"path":"cards/","record":57,"perFile":16384}})"};
    srv.routes["/models/v2/builds/m1/cards/000.bin"] = {200, cards};
    srv.routes["/models/meta.json"] = {200, R"({"build":"m1","rows":{"1":["Chair","prop","","",""],"2":["Table","prop","","",""],"3":["NSFW","prop","","","mature"]}})"};

    ArchiveBrowser browser(ArchiveBrowser::Models);
    browser.setEndpoints(srv.url() + "/models/v2/", srv.url() + "/models/meta.json");
    browser.ensureLoaded();

    CHECK(waitUntil([&]() { return browser.tileCount() == 2; }));
    browser.selectAll();
    CHECK(browser.addButtonLabel().find("2") != std::string::npos);

    std::vector<ImportRequest> reqs;
    browser.onImportRequested = [&](const ImportRequest &r, const std::string &) { reqs.push_back(r); };
    browser.clickAdd();
    CHECK_EQ(reqs.size(), size_t{2});
    CHECK_EQ(reqs[0].kind, std::string("model"));
    CHECK_EQ(reqs[0].scale, std::string("0.25"));
    CHECK_EQ(reqs[0].offset, int64_t{10});
    CHECK_EQ(reqs[0].length, int64_t{20});
    CHECK_EQ(reqs[1].scale, std::string("0.5"));
    CHECK_EQ(reqs[1].offset, int64_t{30});
    CHECK_EQ(reqs[1].length, int64_t{40});
}

void test_downloadManagerQueueAndPopup() {
    resetTestEnv();
    DownloadManager dm;
    DownloadsPopup popup(&dm);

    for (int i = 0; i < 5; ++i) {
        ImportRequest req;
        req.kind = "model";
        req.name = "Item " + std::to_string(i);
        req.urls = {"http://127.0.0.1:1/unreachable"};
        dm.enqueue(req, "", "3.5.20");
    }

    CHECK(dm.runningCount() <= DownloadManager::MaxConcurrent);
    CHECK_EQ(dm.activeCount(), 5);
    dm.cancelAll();
    CHECK_EQ(dm.activeCount(), 0);
    for (const auto &e : dm.entries()) {
        CHECK_EQ(e.state, DownloadEntry::Cancelled);
    }
    dm.clearFinished();
    CHECK(dm.entries().empty());
}

void test_protonRuntimePreparesProcessAndPaths() {
    resetTestEnv();
    std::string tmpRoot = Paths::data() + "/proton-test";
    std::string compat = tmpRoot + "/compat";
    std::string fakeProton = tmpRoot + "/fake-proton";
    Util::ensureDir(compat + "/pfx/drive_c/users/steamuser");
    Util::writeFileAtomic(fakeProton, "#!/bin/sh\nexit 0\n", 0755);

    setenv("OPENKOGAMA_PROTON", fakeProton.c_str(), 1);
    setenv("STEAM_COMPAT_DATA_PATH", compat.c_str(), 1);

    CHECK_EQ(GameRuntime::activeProton(), fakeProton);
    CHECK(GameRuntime::wineAvailable());
    CHECK_EQ(GameRuntime::gameHome(), compat + "/pfx/drive_c/users/steamuser");
    CHECK_EQ(GameRuntime::windowsPath(compat + "/pfx/drive_c/foo/bar.txt"), std::string(R"(C:\foo\bar.txt)"));
    CHECK_EQ(GameRuntime::windowsPath("/tmp/test.log"), std::string(R"(Z:\tmp\test.log)"));

    ChildProcess proc;
    proc.setProgram("/tmp/game.exe");
    proc.setArguments({"-arg1"});
    GameRuntime::prepare(&proc);
    CHECK_EQ(proc.program(), fakeProton);
    CHECK(proc.arguments().size() == 3 && proc.arguments()[0] == "run" && proc.arguments()[1] == "/tmp/game.exe");
    CHECK_EQ(proc.environment().at("STEAM_COMPAT_DATA_PATH"), compat);

    // Managed runtimes scan
    std::string managed = Paths::data() + "/proton/runtimes/GE-Proton9-20";
    Util::ensureDir(managed);
    Util::writeFileAtomic(managed + "/proton", "#!/bin/sh\nexit 0\n", 0755);
    auto builds = GameRuntime::installedProtons();
    CHECK(!builds.empty() && builds[0].name == "GE-Proton9-20");

    unsetenv("OPENKOGAMA_PROTON");
    unsetenv("STEAM_COMPAT_DATA_PATH");
}

void test_tunneledJoinNeverAppliesTcpPatch() {
    resetTestEnv();
    MockServer srv;
    srv.metadata = R"({"title":"Tunneled","udp":9,"features":["player","tcp"]})";
    auto features = ServerFeatures::fetch(srv.url(), 3000);
    CHECK(features.has_value());

    std::string inst = Paths::instances() + "/tcp-test";
    Util::ensureDir(inst + "/Game_Data/Managed");

    int64_t t0 = Util::nowMs();
    std::vector<std::string> active;
    ClientPatches::apply(inst, srv.url(), "3.5.20", features, &active, nullptr, true);
    int64_t elapsed = Util::nowMs() - t0;
    CHECK(elapsed < 1500);
    CHECK(std::find(active.begin(), active.end(), "tcp") == active.end());
}

std::string buildSyntheticAssets(uint32_t format, const std::string &unityVer, int rwDelta, int drdDelta,
                                 int catDelta, uint8_t initRw) {
    std::string ps(256, '\0');
    size_t anchor = 80;
    for (int i = 0; i < 8; ++i) ps[anchor + i] = static_cast<char>(0xFF);
    if (drdDelta >= 0) ps[anchor + drdDelta] = 1;
    ps[anchor + rwDelta] = static_cast<char>(initRw);
    if (catDelta >= 0) {
        ps[anchor + catDelta] = 3; // len = 3
        ps[anchor + catDelta + 4] = 'a';
        ps[anchor + catDelta + 5] = 'b';
        ps[anchor + catDelta + 6] = 'c';
    }

    auto appendBe32 = [](std::string &s, uint32_t v) {
        s.push_back(static_cast<char>((v >> 24) & 0xFF));
        s.push_back(static_cast<char>((v >> 16) & 0xFF));
        s.push_back(static_cast<char>((v >> 8) & 0xFF));
        s.push_back(static_cast<char>(v & 0xFF));
    };
    auto appendBe64 = [&](std::string &s, uint64_t v) {
        appendBe32(s, static_cast<uint32_t>(v >> 32));
        appendBe32(s, static_cast<uint32_t>(v & 0xFFFFFFFF));
    };
    auto appendLe16 = [](std::string &s, uint16_t v) {
        s.push_back(static_cast<char>(v & 0xFF));
        s.push_back(static_cast<char>((v >> 8) & 0xFF));
    };
    auto appendLe32 = [](std::string &s, uint32_t v) {
        s.push_back(static_cast<char>(v & 0xFF));
        s.push_back(static_cast<char>((v >> 8) & 0xFF));
        s.push_back(static_cast<char>((v >> 16) & 0xFF));
        s.push_back(static_cast<char>((v >> 24) & 0xFF));
    };
    auto appendLe64 = [&](std::string &s, uint64_t v) {
        appendLe32(s, static_cast<uint32_t>(v & 0xFFFFFFFF));
        appendLe32(s, static_cast<uint32_t>(v >> 32));
    };

    std::string meta;
    meta += unityVer;
    meta.push_back('\0');
    appendLe32(meta, 5); // targetPlatform
    meta.push_back(0);   // enableTypeTree = false
    appendLe32(meta, 1); // typeCount = 1
    appendLe32(meta, 129); // classId = PlayerSettings
    if (format >= 16) meta.push_back(0);
    if (format >= 17) appendLe16(meta, 0);
    meta.append(16, '\0'); // type hash

    appendLe32(meta, 1); // objectCount = 1
    while (meta.size() % 4 != 0) meta.push_back('\0');
    // Note alignment is relative to file start; pad below cleanly
    size_t hdrSize = (format >= 22) ? 48 : 20;
    while ((hdrSize + meta.size()) % 4 != 0) meta.push_back('\0');
    appendLe64(meta, 1); // pathId
    if (format >= 22) appendLe64(meta, 0);
    else appendLe32(meta, 0);
    appendLe32(meta, static_cast<uint32_t>(ps.size()));
    appendLe32(meta, 0); // typeId
    if (format < 16) {
        appendLe16(meta, 129);
        appendLe16(meta, 0);
    }
    if (format == 15 || format == 16) meta.push_back(0);

    size_t dataOffset = hdrSize + meta.size();
    std::string file;
    if (format >= 22) {
        appendBe32(file, 0);
        appendBe32(file, 0);
        appendBe32(file, format);
        appendBe32(file, 0);
        appendBe32(file, 0);
        appendBe64(file, meta.size());
        appendBe64(file, dataOffset + ps.size());
        appendBe64(file, dataOffset);
        file.push_back(0); // little-endian
        file.append(7, '\0');
    } else {
        appendBe32(file, static_cast<uint32_t>(meta.size()));
        appendBe32(file, static_cast<uint32_t>(dataOffset + ps.size()));
        appendBe32(file, format);
        appendBe32(file, static_cast<uint32_t>(dataOffset));
        file.push_back(0); // little-endian
        file.append(3, '\0');
    }
    file += meta;
    file += ps;
    return file;
}

void test_resizableWindowPatchRewritesAndRestoresOldUnityPlayerSettings() {
    resetTestEnv();

    auto runCase = [&](const std::string &sub, const std::string &fileName, uint32_t fmt,
                       const std::string &ver, int rwDelta, int drdDelta, int catDelta, uint8_t initRw) {
        std::string inst = Paths::instances() + "/" + sub;
        std::string dataDir = inst + "/KoGaMa_Data";
        Util::ensureDir(dataDir);
        std::string target = dataDir + "/" + fileName;
        std::string orig = buildSyntheticAssets(fmt, ver, rwDelta, drdDelta, catDelta, initRw);
        Util::writeFileAtomic(target, orig);

        Settings::setClientPatch("resizable-window", true);
        ClientPatches::apply(inst, "http://127.0.0.1:9", "2.0", std::nullopt, nullptr, nullptr, true);

        bool ok = false;
        std::string after = Util::readFile(target, &ok);
        CHECK(ok);
        if (initRw == 0) {
            CHECK(Util::fileExists(target + ".original"));
            CHECK(after != orig);
            Settings::setClientPatch("resizable-window", false);
            ClientPatches::apply(inst, "http://127.0.0.1:9", "2.0", std::nullopt, nullptr, nullptr, true);
            CHECK(!Util::fileExists(target + ".original"));
            CHECK_EQ(Util::readFile(target), orig);
        } else {
            CHECK(!Util::fileExists(target + ".original"));
            CHECK_EQ(after, orig);
        }
    };

    runCase("u52", "mainData", 15, "5.2.3f1", 34, 12, -1, 0);
    runCase("u538", "globalgamemanagers", 15, "5.3.8f1", 35, 12, -1, 0);
    runCase("u2018", "globalgamemanagers", 17, "2018.4.36f1", 45, 8, 48, 0);
    runCase("u2022", "globalgamemanagers", 22, "2022.3.10f1", 67, -1, 72, 1);

    // boot.config single-instance= stripping & restoration (v1.10.4)
    std::string inst = Paths::instances() + "/bootcfg";
    std::string dataDir = inst + "/KoGaMa_Data";
    Util::ensureDir(dataDir);
    std::string bootCfg = dataDir + "/boot.config";
    std::string origBoot = "gfx-enable-gfx-jobs=1\nsingle-instance=\nwait-for-native-debugger=0\n";
    Util::writeFileAtomic(bootCfg, origBoot);

    Settings::setClientPatch("several-windows", true);
    ClientPatches::apply(inst, "http://127.0.0.1:9", "2.0", std::nullopt, nullptr, nullptr, true);
    CHECK(Util::fileExists(bootCfg + ".original"));
    std::string stripped = Util::readFile(bootCfg);
    CHECK(stripped.find("single-instance") == std::string::npos);
    CHECK(stripped.find("gfx-enable-gfx-jobs=1") != std::string::npos);

    Settings::setClientPatch("several-windows", false);
    ClientPatches::apply(inst, "http://127.0.0.1:9", "2.0", std::nullopt, nullptr, nullptr, true);
    CHECK(!Util::fileExists(bootCfg + ".original"));
    CHECK_EQ(Util::readFile(bootCfg), origBoot);
    Settings::setClientPatch("several-windows", true);

    // Unity 2018.x WM_SIZE(SIZE_MAXIMIZED) -> FullscreenWindow patch & restore
    std::string u2018Inst = Paths::instances() + "/u2018max";
    Util::ensureDir(u2018Inst);
    std::string dllPath = u2018Inst + "/UnityPlayer.dll";
    // Synthetic PE snippet matching Unity 2018.3.14f1 WM_SIZE handler + marker string
    const uint8_t code32[] = {
        0x83, 0xFE, 0x01, 0x75, 0x0C,
        0xC6, 0x05, 0xD0, 0x0E, 0x09, 0x11, 0x01,
        0xE9, 0x2E, 0x04, 0x00, 0x00,
        0x83, 0xFE, 0x02, 0x75, 0x11,
        0xE8, 0xC3, 0xEC, 0x0F, 0x00,
        0x85, 0xC0, 0x74, 0x08,
        0x56, 0x8B, 0xC8, 0xE8, 0x77, 0x0C, 0x00, 0x00,
        0x6A, 0x08, 0x8D
    };
    std::string origDll(64, '\0');
    size_t codeStart = origDll.size();
    origDll.append(reinterpret_cast<const char *>(code32), sizeof(code32));
    origDll.append(32, '\0');
    origDll += "MaximizedWindow is not currently supported on Windows, setting to FullsceenWindow instead";
    origDll.append(32, '\0');
    Util::writeFileAtomic(dllPath, origDll);

    Settings::setClientPatch("resizable-window", true);
    ClientPatches::apply(u2018Inst, "http://127.0.0.1:9", "2.21.1", std::nullopt, nullptr, nullptr, true);
    CHECK(Util::fileExists(dllPath + ".original"));
    std::string patchedDll = Util::readFile(dllPath);
    CHECK_EQ(static_cast<uint8_t>(patchedDll[codeStart + 20]), uint8_t{0xEB}); // jne -> jmp

    Settings::setClientPatch("resizable-window", false);
    ClientPatches::apply(u2018Inst, "http://127.0.0.1:9", "2.21.1", std::nullopt, nullptr, nullptr, true);
    CHECK(!Util::fileExists(dllPath + ".original"));
    CHECK_EQ(Util::readFile(dllPath), origDll);
    Settings::setClientPatch("resizable-window", true);
}

void test_v1104LinksThemeAndOki1Preview() {
    resetTestEnv();

    // Links::importOf supports kind=item
    auto imp = Links::importOf(
        "openkogama://import?kind=item&name=Hoverboard&url=https://cdn.openkogama.org/items/v1/builds/i1/packs/000.bin&offset=12&length=34");
    CHECK(imp.has_value());
    if (imp) {
        CHECK_EQ(imp->kind, std::string("item"));
        CHECK_EQ(imp->name, std::string("Hoverboard"));
        CHECK_EQ(imp->offset, int64_t{12});
        CHECK_EQ(imp->length, int64_t{34});
        CHECK_EQ(imp->urls.size(), size_t{1});
    }

    // Theme::styles() and retro/classic dark behavior
    auto styles = Theme::styles();
    CHECK(std::find(styles.begin(), styles.end(), "retro") != styles.end());
    CHECK(std::find(styles.begin(), styles.end(), "classic") != styles.end());
    CHECK(Theme::alwaysDark("retro"));
    CHECK(!Theme::alwaysDark("classic"));

    Theme::use("retro", "light");
    CHECK_EQ(Theme::style(), std::string("retro"));
    CHECK(Theme::dark());

    Theme::use("classic", "light");
    CHECK_EQ(Theme::style(), std::string("classic"));
    CHECK(!Theme::dark());

    Theme::use("retro", "dark");

    // OKI1 item binary preview rendering (big-endian header + cube stream)
    std::string oki;
    oki += "OKI1";
    auto appendBe32 = [&](uint32_t v) {
        oki.push_back(static_cast<char>((v >> 24) & 0xFF));
        oki.push_back(static_cast<char>((v >> 16) & 0xFF));
        oki.push_back(static_cast<char>((v >> 8) & 0xFF));
        oki.push_back(static_cast<char>(v & 0xFF));
    };
    auto appendBe16 = [&](uint16_t v) {
        oki.push_back(static_cast<char>((v >> 8) & 0xFF));
        oki.push_back(static_cast<char>(v & 0xFF));
    };
    appendBe32(77);         // offset 4: modelId > 0 -> cubesStart = 24
    appendBe32(0);          // offset 8: reserved
    appendBe32(0x3F800000u); // offset 12: scale (1.0f)
    appendBe32(0);          // offset 16: reserved
    appendBe32(0);          // offset 20: reserved
    // Offset 24: Cube payload: 1 cube at (0,0,0), flags=0x07 (identity corners + single material + run=1), material=5
    appendBe32(1);          // cube count
    appendBe16(0);          // x
    appendBe16(0);          // y
    appendBe16(0);          // z
    oki.push_back(static_cast<char>(0x07)); // flags
    oki.push_back(static_cast<char>(5));    // material

    CHECK_EQ(ModelPreview::cubeCount(oki), 1);
    CHECK(ModelPreview::hasScale(oki));
    auto img = ModelPreview::renderRgba(oki, 64, 64);
    CHECK(!img.empty());
    CHECK_EQ(img.rgba.size(), static_cast<size_t>(64 * 64 * 4));
    bool hasOpaque = false;
    for (size_t i = 3; i < img.rgba.size(); i += 4) {
        if (img.rgba[i] > 0) { hasOpaque = true; break; }
    }
    CHECK(hasOpaque);
}

void test_v1104ArchiveItemsBrowseAndFilter() {
    resetTestEnv();
    MockServer srv;

    // 2 item card records (54 bytes each)
    std::string cards(2 * 54, '\0');
    auto putU16 = [&](size_t off, uint16_t v) {
        cards[off] = static_cast<char>(v & 0xFF);
        cards[off + 1] = static_cast<char>((v >> 8) & 0xFF);
    };
    auto putU32 = [&](size_t off, uint32_t v) {
        cards[off] = static_cast<char>(v & 0xFF);
        cards[off + 1] = static_cast<char>((v >> 8) & 0xFF);
        cards[off + 2] = static_cast<char>((v >> 16) & 0xFF);
        cards[off + 3] = static_cast<char>((v >> 24) & 0xFF);
    };
    // Item 1: category 1 (Custom gun), pack 1, offset 16, length 64, mapIdx 0
    putU32(32, 3); putU32(36, 120); cards[40] = 1; cards[41] = 0;
    putU16(42, 1); putU32(44, 16); putU32(48, 64); putU16(52, 0);
    // Item 2: category 6 (Jetpack), pack 2, offset 80, length 96, mapIdx 1
    putU32(54 + 32, 7); putU32(54 + 36, 200); cards[54 + 40] = 6; cards[54 + 41] = 0;
    putU16(54 + 42, 2); putU32(54 + 44, 80); putU32(54 + 48, 96); putU16(54 + 52, 1);

    srv.routes["/items/v1/latest.json"] = {200,
        R"JSON({"build":"i1","items":2,"cards":{"path":"cards/","record":54,"perFile":16384},"maps":"maps.json"})JSON"};
    srv.routes["/items/v1/builds/i1/cards/000.bin"] = {200, cards};
    srv.routes["/items/v1/builds/i1/maps.json"] = {200, R"JSON(["Laser Blaster","Sky Jetpack"])JSON"};

    ArchiveBrowser browser(ArchiveBrowser::Items);
    browser.setEndpoints(srv.url() + "/items/v1/", "");
    browser.ensureLoaded();

    CHECK(waitUntil([&]() { return browser.tileCount() == 2; }));
    browser.setSearchText("Jetpack");
    CHECK_EQ(browser.tileCount(), size_t{1});

    std::vector<ImportRequest> reqs;
    browser.onImportRequested = [&](const ImportRequest &r, const std::string &) { reqs.push_back(r); };
    browser.selectIndex(0);
    browser.clickAdd();
    CHECK_EQ(reqs.size(), size_t{1});
    CHECK_EQ(reqs[0].kind, std::string("item"));
    CHECK_EQ(reqs[0].name, std::string("Sky Jetpack"));
    CHECK_EQ(reqs[0].offset, int64_t{80});
    CHECK_EQ(reqs[0].length, int64_t{96});
}

void test_linksSchemeRegistrationAndForwarding() {
    resetTestEnv();

    // Verify openkogama://signed-in parsing (with and without trailing slash)
    CHECK_EQ(Links::signInCodeOf("openkogama://signed-in?code=ABC_123-xyz"), std::string("ABC_123-xyz"));
    CHECK_EQ(Links::signInCodeOf("openkogama://signed-in/?code=SLASH_OK"), std::string("SLASH_OK"));

    // Verify IPC socket listen + forward + Wayland XDG_ACTIVATION_TOKEN forwarding
    std::string runtimeDir = Paths::data() + "/xdg-runtime-test";
    Util::ensureDir(runtimeDir);
    std::string oldRuntime = Util::envOr("XDG_RUNTIME_DIR");
    std::string oldAct = Util::envOr("XDG_ACTIVATION_TOKEN");
    setenv("XDG_RUNTIME_DIR", runtimeDir.c_str(), 1);
    setenv("XDG_ACTIVATION_TOKEN", "wayland-token-42", 1);

    std::string received;
    Links::listen([&](const std::string &link) { received = link; });
    CHECK(Links::forward("openkogama://signed-in?code=HELLO_WEB"));
    CHECK(waitUntil([&]() { return !received.empty(); }));
    CHECK_EQ(received, std::string("openkogama://signed-in?code=HELLO_WEB"));
    CHECK_EQ(Links::signInCodeOf(received), std::string("HELLO_WEB"));
    CHECK_EQ(Links::takeStartupToken(), std::string("wayland-token-42"));
    Links::stopListening();

    if (oldRuntime.empty()) unsetenv("XDG_RUNTIME_DIR");
    else setenv("XDG_RUNTIME_DIR", oldRuntime.c_str(), 1);
    if (oldAct.empty()) unsetenv("XDG_ACTIVATION_TOKEN");
    else setenv("XDG_ACTIVATION_TOKEN", oldAct.c_str(), 1);

    // Verify .desktop & mimeapps.list scheme registration in isolated XDG dirs
    std::string xdgData = Paths::data() + "/xdg-data-test";
    std::string xdgConfig = Paths::data() + "/xdg-config-test";
    std::string oldData = Util::envOr("XDG_DATA_HOME");
    std::string oldConfig = Util::envOr("XDG_CONFIG_HOME");
    setenv("XDG_DATA_HOME", xdgData.c_str(), 1);
    setenv("XDG_CONFIG_HOME", xdgConfig.c_str(), 1);

    Links::registerSchemeFor("/opt/openkogama/openkogama-launcher");

    std::string desktop = Util::readFile(xdgData + "/applications/openkogama-launcher.desktop");
    CHECK(desktop.find("Exec=\"/opt/openkogama/openkogama-launcher\" %u") != std::string::npos);
    CHECK(desktop.find("MimeType=x-scheme-handler/openkogama;") != std::string::npos);
    CHECK(desktop.find("StartupWMClass=openkogama-launcher") != std::string::npos);

    std::string mimeapps = Util::readFile(xdgConfig + "/mimeapps.list");
    CHECK(mimeapps.find("x-scheme-handler/openkogama=openkogama-launcher.desktop") != std::string::npos);

    if (oldData.empty()) unsetenv("XDG_DATA_HOME");
    else setenv("XDG_DATA_HOME", oldData.c_str(), 1);
    if (oldConfig.empty()) unsetenv("XDG_CONFIG_HOME");
    else setenv("XDG_CONFIG_HOME", oldConfig.c_str(), 1);
}

void test_pluginsPageHandlesNullJsonErrorAndDestruction() {
    resetTestEnv();

    // JsonUtil must never throw on null or mismatched types
    auto j = nlohmann::json::parse(R"JSON({"error":null,"count":null,"ok":null,"ratio":null,"wrong":123})JSON");
    CHECK_EQ(JsonUtil::get(j, "error", ""), std::string(""));
    CHECK_EQ(JsonUtil::get(j, "wrong", "fallback"), std::string("fallback"));
    CHECK_EQ(JsonUtil::get(j, "count", 7), 7);
    CHECK_EQ(JsonUtil::get(j, "ok", true), true);
    CHECK_EQ(JsonUtil::get(j, "ratio", 0.5f), 0.5f);

    // PluginsPage must handle server JSON with "error": null without crashing
    MockServer srv;
    srv.routes["/api/admin/plugins"] = {
        200,
        R"JSON([{"file":"kogamatools.dll","plugins":["KogamaTools.KogamaToolsPlugin"],"error":null}])JSON"
    };
    std::string prevUrl = LocalServerUrl;
    LocalServerUrl = srv.url();

    Util::ensureDir(Paths::serverData() + "/plugins");
    Util::writeFileAtomic(Paths::serverData() + "/plugins/kogamatools.dll", "MZ");

    {
        PluginsPage page;
        page.onShown();
        CHECK(waitUntil([&]() { return !srv.recordedRequests().empty(); }));
        // Process response callback on main loop (would crash with nlohmann::type_error before fix)
        for (int i = 0; i < 20; ++i) {
            GtkUtil::processEvents();
            usleep(5000);
        }
        // Trigger another async request and immediately destroy page to verify AliveToken safety
        page.onShown();
    }
    for (int i = 0; i < 20; ++i) {
        GtkUtil::processEvents();
        usleep(5000);
    }

    LocalServerUrl = prevUrl;
}

} // namespace

void test_worldPublishedDateAndArchiveLookup() {
    resetTestEnv();
    CHECK(Settings::worldPublishedDate(7).empty());
    Settings::setWorldPublishedDate(7, "2019-04-29");
    CHECK_EQ(Settings::worldPublishedDate(7), std::string("2019-04-29"));
    Settings::removeWorldPublishedDate(7);
    CHECK(Settings::worldPublishedDate(7).empty());

    std::string cacheDir = Paths::data() + "/cache/archive";
    Util::ensureDir(cacheDir);
    std::string idxJson = R"({
        "fields": ["id", "name", "published"],
        "rows": [
            ["1", ">WAR 4<", "2025-11-24"],
            ["2", "Granny - Horror Game [REMAKE]", "2018-05-12"],
            ["3", "Empty Date Map", ""]
        ]
    })";
    CHECK(Util::writeFileAtomic(cacheDir + "/maps-community-1-index.json", idxJson));

    CHECK_EQ(Settings::lookupCachedArchiveMapDate(">WAR 4<"), std::string("2025-11-24"));
    CHECK_EQ(Settings::lookupCachedArchiveMapDate("Granny - Horror Game  [REMAKE]"), std::string("2018-05-12"));
    CHECK(Settings::lookupCachedArchiveMapDate("Empty Date Map").empty());
    CHECK(Settings::lookupCachedArchiveMapDate("Unknown World").empty());
}

void test_linuxUiDispatcherSelectsBackend() {
    resetTestEnv();
    std::string buildDir = fs::path(Util::executablePath()).parent_path().string();
    std::string dispatchSrc = buildDir + "/openkogama-launcher-dispatch";
    CHECK(Util::fileExists(dispatchSrc));

    std::string stage = Paths::data() + "/dispatch-stage";
    Util::ensureDir(stage);
    std::string wrapper = stage + "/openkogama-launcher";
    std::error_code ec;
    fs::copy_file(dispatchSrc, wrapper, fs::copy_options::overwrite_existing, ec);
    CHECK(!ec);
    chmod(wrapper.c_str(), 0755);

    std::string gtk3Stub = stage + "/openkogama-launcher-gtk3";
    std::string qt6Stub = stage + "/openkogama-launcher-qt6";
    CHECK(Util::writeFileAtomic(gtk3Stub, "#!/bin/sh\necho \"GTK3|$OPENKOGAMA_LAUNCHER_EXE|$*\"\n", 0755));
    CHECK(Util::writeFileAtomic(qt6Stub, "#!/bin/sh\necho \"QT6|$OPENKOGAMA_LAUNCHER_EXE|$*\"\n", 0755));

    auto runCase = [&](const std::vector<std::string> &args,
                       const std::map<std::string, std::string> &env) -> std::string {
        ChildProcess p;
        p.setProgram(wrapper);
        p.setArguments(args);
        auto e = ChildProcess::currentEnvironment();
        e.erase("OPENKOGAMA_UI");
        e.erase("OPENKOGAMA_TEST_NO_GTK3");
        e.erase("OPENKOGAMA_LAUNCHER_EXE");
        e.erase("APPIMAGE");
        e.erase("XDG_CURRENT_DESKTOP");
        e.erase("DESKTOP_SESSION");
        for (const auto &[k, v] : env) e[k] = v;
        p.setEnvironment(e);
        auto r = p.runSync(5000);
        if (r.exitCode != 0) return "EXIT=" + std::to_string(r.exitCode);
        return Util::trim(r.output);
    };

    // XFCE / GNOME desktop -> GTK3
    CHECK_EQ(runCase({"--print-ui"}, {{"XDG_CURRENT_DESKTOP", "XFCE"}, {"DESKTOP_SESSION", "xfce"}}),
             std::string("gtk3"));
    CHECK_EQ(runCase({"--print-ui"}, {{"XDG_CURRENT_DESKTOP", "ubuntu:GNOME"}, {"DESKTOP_SESSION", "ubuntu"}}),
             std::string("gtk3"));

    // KDE Plasma / LXQt desktop -> Qt6
    CHECK_EQ(runCase({"--print-ui"}, {{"XDG_CURRENT_DESKTOP", "KDE"}, {"DESKTOP_SESSION", "plasma"}}),
             std::string("qt6"));
    CHECK_EQ(runCase({"--print-ui"}, {{"XDG_CURRENT_DESKTOP", "LXQt"}, {"DESKTOP_SESSION", "lxqt"}}),
             std::string("qt6"));

    // Explicit overrides (--ui and OPENKOGAMA_UI)
    CHECK_EQ(runCase({"--ui=qt6", "--print-ui"}, {{"XDG_CURRENT_DESKTOP", "XFCE"}}), std::string("qt6"));
    CHECK_EQ(runCase({"--print-ui"}, {{"XDG_CURRENT_DESKTOP", "KDE"}, {"OPENKOGAMA_UI", "gtk3"}}), std::string("gtk3"));

    // Missing GTK3 runtime -> automatic fallback to bundled Qt6
    CHECK_EQ(runCase({"--print-ui"}, {{"XDG_CURRENT_DESKTOP", "XFCE"}, {"OPENKOGAMA_TEST_NO_GTK3", "1"}}),
             std::string("qt6"));

    // Real execv forwards arguments (stripping --ui) and exports OPENKOGAMA_LAUNCHER_EXE
    std::string out = runCase({"--ui=gtk3", "openkogama://join?server=example.org"}, {{"XDG_CURRENT_DESKTOP", "KDE"}});
    CHECK_EQ(out, "GTK3|" + wrapper + "|openkogama://join?server=example.org");
}

int main(int argc, char *argv[]) {
    // Self-reexec modes for mocking tunnel & game client
    if (argc >= 2 && std::string_view(argv[1]) == "tunnel") {
        if (argc >= 3 && std::string_view(argv[2]) == "host") {
            std::cout << "code ABCDEF\nplayers 1\n" << std::flush;
            sleep(5);
            return 0;
        }
        std::cout << R"JSON(found {"title":"Fake world (Ann)","version":"3.5.20","world":4})JSON" << "\n" << std::flush;
        return 0;
    }
    if (argc >= 2 && Util::startsWith(argv[1], "kogamaPackage:")) {
        std::string b64 = std::string(argv[1]).substr(std::strlen("kogamaPackage:"));
        std::string session = Util::base64Decode(b64);
        nlohmann::json cap = {{"session", session}, {"cwd", fs::current_path().string()}};
        Util::writeFileAtomic("launch-capture.json", cap.dump());
        return 0;
    }

    gtk_init(&argc, &argv);
    Http::init();
    GtkUtil::setHeadlessTestMode(true);
    I18n::load("en");

    std::string testRoot = Util::tempDir() + "/openkogama-gtk3-tests-" + std::to_string(getpid());
    Paths::setDataOverride(testRoot);
    Util::ensureDir(testRoot);

    struct Case { const char *name; void (*fn)(); };
    const Case cases[] = {
        {"metadataJoinAndOfflineCache", test_metadataJoinAndOfflineCache},
        {"rejectsOversizedImageAndTruncatesTitle", test_rejectsOversizedImageAndTruncatesTitle},
        {"rejectsInvalidImagesAndExternalThumbnailURLs", test_rejectsInvalidImagesAndExternalThumbnailURLs},
        {"oldServerUsesOnlyPingFallback", test_oldServerUsesOnlyPingFallback},
        {"preservesUnicodeTitles", test_preservesUnicodeTitles},
        {"publicListShowsAndSavesServers", test_publicListShowsAndSavesServers},
        {"joinStartsGameWithServerSession", test_joinStartsGameWithServerSession},
        {"codeShowsHostedWorld", test_codeShowsHostedWorld},
        {"hostingShowsCodeAndFriends", test_hostingShowsCodeAndFriends},
        {"serverSettingsCheckTheJson", test_serverSettingsCheckTheJson},
        {"archiveMapsBrowseFilterAndImport", test_archiveMapsBrowseFilterAndImport},
        {"clientVersionMatchingByMapYear", test_clientVersionMatchingByMapYear},
        {"archiveAvatarsBrowseFilterAndImport", test_archiveAvatarsBrowseFilterAndImport},
        {"archiveModelsMultiSelectAndImport", test_archiveModelsMultiSelectAndImport},
        {"downloadManagerQueueAndPopup", test_downloadManagerQueueAndPopup},
        {"protonRuntimePreparesProcessAndPaths", test_protonRuntimePreparesProcessAndPaths},
        {"tunneledJoinNeverAppliesTcpPatch", test_tunneledJoinNeverAppliesTcpPatch},
        {"resizableWindowPatchRewritesAndRestoresOldUnityPlayerSettings",
         test_resizableWindowPatchRewritesAndRestoresOldUnityPlayerSettings},
        {"v1104LinksThemeAndOki1Preview", test_v1104LinksThemeAndOki1Preview},
        {"v1104ArchiveItemsBrowseAndFilter", test_v1104ArchiveItemsBrowseAndFilter},
        {"linksSchemeRegistrationAndForwarding", test_linksSchemeRegistrationAndForwarding},
        {"pluginsPageHandlesNullJsonErrorAndDestruction", test_pluginsPageHandlesNullJsonErrorAndDestruction},
        {"worldPublishedDateAndArchiveLookup", test_worldPublishedDateAndArchiveLookup},
        {"linuxUiDispatcherSelectsBackend", test_linuxUiDispatcherSelectsBackend},
    };

    for (const auto &c : cases) {
        int before = g_failed;
        std::cout << "[RUN ] " << c.name << std::endl;
        c.fn();
        if (g_failed == before) {
            std::cout << "[PASS] " << c.name << std::endl;
        } else {
            std::cout << "[FAIL] " << c.name << std::endl;
        }
    }

    Util::removeRecursive(testRoot);
    std::cout << (g_failed == 0 ? "ALL TESTS PASSED" : ("TESTS FAILED: " + std::to_string(g_failed))) << std::endl;
    return g_failed == 0 ? 0 : 1;
}
