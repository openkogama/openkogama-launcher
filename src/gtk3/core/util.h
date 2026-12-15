#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Util {

// String helpers
std::string trim(std::string_view s);
std::string toLower(std::string_view s);
std::string toUpper(std::string_view s);
bool startsWith(std::string_view s, std::string_view prefix);
bool endsWith(std::string_view s, std::string_view suffix);
bool startsWithI(std::string_view s, std::string_view prefix);
bool endsWithI(std::string_view s, std::string_view suffix);
bool equalsI(std::string_view a, std::string_view b);
bool containsI(std::string_view haystack, std::string_view needle);
std::string replaceAll(std::string s, std::string_view from, std::string_view to);
std::vector<std::string> split(std::string_view s, char delim, bool skipEmpty = false);
std::vector<std::string> splitWhitespace(std::string_view s);
std::string join(const std::vector<std::string> &parts, std::string_view sep);
std::string simplified(std::string_view s);

// UTF-8 helpers
std::string utf8Truncate(std::string_view s, size_t maxCodepoints);
std::string sanitizeTitle(std::string_view s, size_t maxCodepoints = 40);

// Formatting
std::string formatBytes(int64_t bytes);
std::string formatInt(int64_t value);
std::string formatLocalDateTime(int64_t epochSecs);
std::string formatIsoDateDDMMYYYY(int64_t epochSecs);
std::string currentIsoUtc();
std::string currentTimestampCompact(); // yyyyMMdd-HHmmss-zzz
int64_t nowMs();
int64_t nowSec();
std::optional<int64_t> parseIsoDateTime(std::string_view iso);

// Version comparison (matches QVersionNumber)
struct Version {
    std::vector<int> segments;
    bool valid() const { return !segments.empty(); }
    static Version parse(std::string_view text);
    static int compare(const Version &a, const Version &b);
    bool operator==(const Version &o) const { return compare(*this, o) == 0; }
    bool operator<(const Version &o) const { return compare(*this, o) < 0; }
    bool operator<=(const Version &o) const { return compare(*this, o) <= 0; }
    bool operator>(const Version &o) const { return compare(*this, o) > 0; }
    bool operator>=(const Version &o) const { return compare(*this, o) >= 0; }
};

// Crypto, random, encoding
std::string sha256Hex(std::string_view data);
std::string sha512Hex(std::string_view data);
std::string randomBytes(size_t count);
std::string base64Encode(std::string_view data);
std::string base64UrlEncode(std::string_view data);
std::string base64Decode(std::string_view b64);
std::string urlEncode(std::string_view s);
std::string urlDecode(std::string_view s);
std::string uuid128();

// Zlib (RFC 1950)
std::string zlibCompress(std::string_view data, int level = 9);
std::string zlibDecompressIfZlib(std::string_view data, bool *ok = nullptr);

// URL parsing
struct Url {
    std::string scheme;   // lowercased
    std::string userInfo;
    std::string host;
    int port = -1;        // -1 = omitted, 0 = explicitly invalid
    std::string path;
    std::string query;
    std::string fragment;
    bool valid = false;

    static Url parse(std::string_view input);
    std::string toString(bool includePath = true) const;
    std::vector<std::pair<std::string, std::string>> queryItems() const;
    std::optional<std::string> queryParam(std::string_view key) const;
    bool isLoopbackHost() const;
    bool isIpAddress() const;
};

// Filesystem helpers
std::string readFile(const std::string &path, bool *ok = nullptr);
bool writeFileAtomic(const std::string &path, std::string_view data, int mode = -1);
bool ensureDir(const std::string &path);
bool removeRecursive(const std::string &path);
bool copyRecursive(const std::string &src, const std::string &dst);
bool fileExists(const std::string &path);
bool dirExists(const std::string &path);
bool isExecutableFile(const std::string &path);
int64_t fileSize(const std::string &path);
int64_t fileMtimeSec(const std::string &path);
std::string executableDir();
std::string executablePath();
std::string tempDir();
std::string envOr(const char *name, std::string_view fallback = {});
std::string cleanPath(const std::string &path);
std::string safeFileName(std::string_view name, std::string_view fallback = "item");
std::string uniqueFilePath(const std::string &dir, const std::string &baseName, const std::string &ext);
void openExternalUrl(const std::string &url);
void openInFileManager(const std::string &dirPath);

// GLib / GTK main-loop helpers
void postToMain(std::function<void()> fn);
unsigned int postAfterMs(unsigned int ms, std::function<void()> fn);
unsigned int addRepeatingTimerMs(unsigned int ms, std::function<bool()> fn);
void cancelTimer(unsigned int &id);

// Lifetime guard token for async callbacks
using AliveToken = std::shared_ptr<bool>;
inline AliveToken makeAliveToken() { return std::make_shared<bool>(true); }

// Network / socket helpers
bool isPortAvailable(int port, bool checkUdp = false);
int pickFreePort(int preferred, bool checkUdp = false);

} // namespace Util
