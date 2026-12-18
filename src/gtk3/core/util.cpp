#include "core/util.h"

#include <glib.h>
#include <gio/gio.h>
#include <zlib.h>

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <netinet/in.h>
#include <random>
#include <sstream>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace Util {

std::string trim(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return std::string(s.substr(start, end - start));
}

std::string toLower(std::string_view s) {
    gchar *lower = g_utf8_strdown(s.data(), static_cast<gssize>(s.size()));
    std::string out = lower ? lower : std::string(s);
    g_free(lower);
    return out;
}

std::string toUpper(std::string_view s) {
    gchar *upper = g_utf8_strup(s.data(), static_cast<gssize>(s.size()));
    std::string out = upper ? upper : std::string(s);
    g_free(upper);
    return out;
}

bool startsWith(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

bool endsWith(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool startsWithI(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

bool endsWithI(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size()) return false;
    size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i])))
            return false;
    }
    return true;
}

bool equalsI(std::string_view a, std::string_view b) {
    return a.size() == b.size() && startsWithI(a, b);
}

bool containsI(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    std::string h = toLower(haystack);
    std::string n = toLower(needle);
    return h.find(n) != std::string::npos;
}

std::string replaceAll(std::string s, std::string_view from, std::string_view to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::vector<std::string> split(std::string_view s, char delim, bool skipEmpty) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find(delim, start);
        std::string_view piece = (pos == std::string_view::npos) ? s.substr(start) : s.substr(start, pos - start);
        if (!skipEmpty || !piece.empty()) out.emplace_back(piece);
        if (pos == std::string_view::npos) break;
        start = pos + 1;
    }
    return out;
}

std::vector<std::string> splitWhitespace(std::string_view s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        size_t start = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (i > start) out.emplace_back(s.substr(start, i - start));
    }
    return out;
}

std::string join(const std::vector<std::string> &parts, std::string_view sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out.append(sep);
        out.append(parts[i]);
    }
    return out;
}

std::string simplified(std::string_view s) {
    return join(splitWhitespace(s), " ");
}

std::string utf8Truncate(std::string_view s, size_t maxCodepoints) {
    std::string valid;
    if (!g_utf8_validate(s.data(), static_cast<gssize>(s.size()), nullptr)) {
        gchar *fixed = g_utf8_make_valid(s.data(), static_cast<gssize>(s.size()));
        valid = fixed ? fixed : "";
        g_free(fixed);
        s = valid;
    }
    const char *p = s.data();
    const char *end = s.data() + s.size();
    size_t count = 0;
    while (p < end && count < maxCodepoints) {
        p = g_utf8_next_char(p);
        ++count;
    }
    return std::string(s.data(), static_cast<size_t>(p - s.data()));
}

std::string sanitizeTitle(std::string_view s, size_t maxCodepoints) {
    std::string valid;
    if (!g_utf8_validate(s.data(), static_cast<gssize>(s.size()), nullptr)) {
        gchar *fixed = g_utf8_make_valid(s.data(), static_cast<gssize>(s.size()));
        valid = fixed ? fixed : "";
        g_free(fixed);
        s = valid;
    }
    std::string out;
    const char *p = s.data();
    const char *end = s.data() + s.size();
    bool prevSpace = true;
    size_t count = 0;
    while (p < end && count < maxCodepoints) {
        gunichar ch = g_utf8_get_char(p);
        const char *next = g_utf8_next_char(p);
        if (g_unichar_isspace(ch)) {
            if (!prevSpace) {
                out.push_back(' ');
                prevSpace = true;
                ++count;
            }
        } else if (g_unichar_isprint(ch) && !g_unichar_iscntrl(ch)) {
            out.append(p, static_cast<size_t>(next - p));
            prevSpace = false;
            ++count;
        }
        p = next;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return utf8Truncate(out, maxCodepoints);
}

std::string formatBytes(int64_t bytes) {
    if (bytes < 0) bytes = 0;
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    int idx = 0;
    while (value >= 1024.0 && idx < 4) {
        value /= 1024.0;
        ++idx;
    }
    char buf[64];
    if (idx == 0) {
        std::snprintf(buf, sizeof(buf), "%lld B", static_cast<long long>(bytes));
    } else if (value >= 100.0) {
        std::snprintf(buf, sizeof(buf), "%.0f %s", value, units[idx]);
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f %s", value, units[idx]);
    }
    return buf;
}

std::string formatInt(int64_t value) {
    bool neg = value < 0;
    std::string digits = std::to_string(neg ? -value : value);
    std::string out;
    int count = 0;
    for (int i = static_cast<int>(digits.size()) - 1; i >= 0; --i) {
        if (count > 0 && count % 3 == 0) out.push_back(',');
        out.push_back(digits[static_cast<size_t>(i)]);
        ++count;
    }
    if (neg) out.push_back('-');
    std::reverse(out.begin(), out.end());
    return out;
}

std::string formatLocalDateTime(int64_t epochSecs) {
    std::time_t t = static_cast<std::time_t>(epochSecs);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    return buf;
}

std::string formatIsoDateDDMMYYYY(int64_t epochSecs) {
    std::time_t t = static_cast<std::time_t>(epochSecs);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%d/%m/%Y", &tm);
    return buf;
}

std::string currentIsoUtc() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

std::string currentTimestampCompact() {
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
    char out[80];
    std::snprintf(out, sizeof(out), "%s-%03d", buf, static_cast<int>(ms.count()));
    return out;
}

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t nowSec() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::optional<int64_t> parseIsoDateTime(std::string_view iso) {
    if (iso.empty()) return std::nullopt;
    std::string s = trim(iso);
    GDateTime *dt = g_date_time_new_from_iso8601(s.c_str(), nullptr);
    if (!dt && s.size() == 10 && s[4] == '-' && s[7] == '-') {
        std::string full = s + "T00:00:00Z";
        dt = g_date_time_new_from_iso8601(full.c_str(), nullptr);
    }
    if (!dt) return std::nullopt;
    int64_t secs = g_date_time_to_unix(dt);
    g_date_time_unref(dt);
    return secs;
}

Version Version::parse(std::string_view text) {
    Version v;
    size_t i = 0;
    while (i < text.size()) {
        if (!std::isdigit(static_cast<unsigned char>(text[i]))) break;
        int val = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
            val = val * 10 + (text[i] - '0');
            ++i;
        }
        v.segments.push_back(val);
        if (i < text.size() && text[i] == '.') {
            ++i;
        } else {
            break;
        }
    }
    return v;
}

int Version::compare(const Version &a, const Version &b) {
    size_t n = std::max(a.segments.size(), b.segments.size());
    for (size_t i = 0; i < n; ++i) {
        int sa = i < a.segments.size() ? a.segments[i] : 0;
        int sb = i < b.segments.size() ? b.segments[i] : 0;
        if (sa < sb) return -1;
        if (sa > sb) return 1;
    }
    return 0;
}

std::string sha256Hex(std::string_view data) {
    GChecksum *cs = g_checksum_new(G_CHECKSUM_SHA256);
    g_checksum_update(cs, reinterpret_cast<const guchar *>(data.data()), static_cast<gssize>(data.size()));
    std::string hex = g_checksum_get_string(cs);
    g_checksum_free(cs);
    return hex;
}

std::string sha512Hex(std::string_view data) {
    GChecksum *cs = g_checksum_new(G_CHECKSUM_SHA512);
    g_checksum_update(cs, reinterpret_cast<const guchar *>(data.data()), static_cast<gssize>(data.size()));
    std::string hex = g_checksum_get_string(cs);
    g_checksum_free(cs);
    return hex;
}

std::string randomBytes(size_t count) {
    std::string buf(count, '\0');
    size_t filled = 0;
    while (filled < count) {
        ssize_t n = getrandom(buf.data() + filled, count - filled, 0);
        if (n > 0) {
            filled += static_cast<size_t>(n);
        } else {
            int fd = open("/dev/urandom", O_RDONLY);
            if (fd >= 0) {
                ssize_t r = read(fd, buf.data() + filled, count - filled);
                close(fd);
                if (r > 0) filled += static_cast<size_t>(r);
            } else {
                std::random_device rd;
                while (filled < count) buf[filled++] = static_cast<char>(rd() & 0xFF);
            }
        }
    }
    return buf;
}

std::string base64Encode(std::string_view data) {
    if (data.empty()) return {};
    gchar *enc = g_base64_encode(reinterpret_cast<const guchar *>(data.data()), data.size());
    std::string out = enc ? enc : "";
    g_free(enc);
    return out;
}

std::string base64UrlEncode(std::string_view data) {
    std::string s = base64Encode(data);
    for (char &c : s) {
        if (c == '+') c = '-';
        else if (c == '/') c = '_';
    }
    while (!s.empty() && s.back() == '=') s.pop_back();
    return s;
}

std::string base64Decode(std::string_view b64) {
    if (b64.empty()) return {};
    std::string s(b64);
    gsize outLen = 0;
    guchar *dec = g_base64_decode(s.c_str(), &outLen);
    std::string out(reinterpret_cast<const char *>(dec), outLen);
    g_free(dec);
    return out;
}

std::string urlEncode(std::string_view s) {
    std::string out;
    out.reserve(s.size() * 3);
    static const char hex[] = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

std::string urlDecode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string uuid128() {
    std::string bytes = randomBytes(16);
    bytes[6] = static_cast<char>((static_cast<unsigned char>(bytes[6]) & 0x0F) | 0x40);
    bytes[8] = static_cast<char>((static_cast<unsigned char>(bytes[8]) & 0x3F) | 0x80);
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(32);
    for (unsigned char c : bytes) {
        out.push_back(hex[c >> 4]);
        out.push_back(hex[c & 0x0F]);
    }
    return out;
}

std::string zlibCompress(std::string_view data, int level) {
    uLongf destLen = compressBound(static_cast<uLong>(data.size()));
    std::string out(destLen, '\0');
    int rc = compress2(reinterpret_cast<Bytef *>(out.data()), &destLen,
                       reinterpret_cast<const Bytef *>(data.data()),
                       static_cast<uLong>(data.size()), level);
    if (rc != Z_OK) return {};
    out.resize(destLen);
    return out;
}

std::string zlibDecompressIfZlib(std::string_view data, bool *ok) {
    if (ok) *ok = true;
    if (data.size() < 2) return std::string(data);
    unsigned char b0 = static_cast<unsigned char>(data[0]);
    unsigned char b1 = static_cast<unsigned char>(data[1]);
    bool looksZlib = ((b0 & 0x0F) == 0x08) && (((static_cast<unsigned>(b0) << 8) | b1) % 31 == 0);
    if (!looksZlib) return std::string(data);

    z_stream strm{};
    strm.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
    strm.avail_in = static_cast<uInt>(data.size());
    if (inflateInit(&strm) != Z_OK) {
        if (ok) *ok = false;
        return {};
    }
    std::string out;
    char chunk[65536];
    int ret = Z_OK;
    do {
        strm.next_out = reinterpret_cast<Bytef *>(chunk);
        strm.avail_out = sizeof(chunk);
        ret = inflate(&strm, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&strm);
            if (ok) *ok = false;
            return {};
        }
        size_t have = sizeof(chunk) - strm.avail_out;
        out.append(chunk, have);
        if (out.size() > 256ULL * 1024ULL * 1024ULL) {
            inflateEnd(&strm);
            if (ok) *ok = false;
            return {};
        }
    } while (ret != Z_STREAM_END);
    inflateEnd(&strm);
    return out;
}

Url Url::parse(std::string_view input) {
    Url u;
    std::string s = trim(input);
    if (s.empty()) return u;

    // Check scheme://
    size_t schemeEnd = s.find("://");
    if (schemeEnd == std::string::npos || schemeEnd == 0) return u;
    for (size_t i = 0; i < schemeEnd; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (!(std::isalnum(c) || c == '+' || c == '-' || c == '.')) return u;
    }
    u.scheme = toLower(s.substr(0, schemeEnd));

    size_t pos = schemeEnd + 3;
    // Split fragment
    size_t fragPos = s.find('#', pos);
    if (fragPos != std::string::npos) {
        u.fragment = s.substr(fragPos + 1);
        s.resize(fragPos);
    }
    // Split query
    size_t queryPos = s.find('?', pos);
    if (queryPos != std::string::npos) {
        u.query = s.substr(queryPos + 1);
        s.resize(queryPos);
    }
    // Split authority and path
    size_t slashPos = s.find('/', pos);
    std::string authority;
    if (slashPos != std::string::npos) {
        authority = s.substr(pos, slashPos - pos);
        u.path = s.substr(slashPos);
    } else {
        authority = s.substr(pos);
        u.path = "";
    }

    // Check userinfo
    size_t atPos = authority.find('@');
    if (atPos != std::string::npos) {
        u.userInfo = authority.substr(0, atPos);
        authority = authority.substr(atPos + 1);
    }

    // Parse host and optional port (handling IPv6 [::1]:port)
    if (!authority.empty() && authority[0] == '[') {
        size_t closeBracket = authority.find(']');
        if (closeBracket == std::string::npos) return u;
        u.host = authority.substr(1, closeBracket - 1);
        if (closeBracket + 1 < authority.size()) {
            if (authority[closeBracket + 1] != ':') return u;
            std::string portStr = authority.substr(closeBracket + 2);
            if (portStr.empty()) return u;
            for (char c : portStr) {
                if (!std::isdigit(static_cast<unsigned char>(c))) return u;
            }
            long p = std::strtol(portStr.c_str(), nullptr, 10);
            if (p < 0 || p > 65535) return u;
            u.port = static_cast<int>(p);
        }
    } else {
        size_t colonPos = authority.rfind(':');
        if (colonPos != std::string::npos) {
            u.host = authority.substr(0, colonPos);
            std::string portStr = authority.substr(colonPos + 1);
            if (portStr.empty()) return u;
            for (char c : portStr) {
                if (!std::isdigit(static_cast<unsigned char>(c))) return u;
            }
            long p = std::strtol(portStr.c_str(), nullptr, 10);
            if (p < 0 || p > 65535) return u;
            u.port = static_cast<int>(p);
        } else {
            u.host = authority;
        }
    }

    // Reject whitespace or control chars in host
    for (unsigned char c : u.host) {
        if (c <= 0x20 || c >= 0x7F) return u;
    }

    u.valid = true;
    return u;
}

std::string Url::toString(bool includePath) const {
    if (!valid) return {};
    std::string out = scheme + "://";
    if (!userInfo.empty()) out += userInfo + "@";
    if (host.find(':') != std::string::npos) {
        out += "[" + host + "]";
    } else {
        out += host;
    }
    if (port > 0) out += ":" + std::to_string(port);
    if (includePath) out += path;
    if (!query.empty()) out += "?" + query;
    if (!fragment.empty()) out += "#" + fragment;
    return out;
}

std::vector<std::pair<std::string, std::string>> Url::queryItems() const {
    std::vector<std::pair<std::string, std::string>> out;
    if (query.empty()) return out;
    for (const auto &part : split(query, '&', true)) {
        size_t eq = part.find('=');
        if (eq == std::string::npos) {
            out.emplace_back(urlDecode(part), "");
        } else {
            out.emplace_back(urlDecode(part.substr(0, eq)), urlDecode(part.substr(eq + 1)));
        }
    }
    return out;
}

std::optional<std::string> Url::queryParam(std::string_view key) const {
    for (const auto &[k, v] : queryItems()) {
        if (k == key) return v;
    }
    return std::nullopt;
}

bool Url::isIpAddress() const {
    if (host.empty()) return false;
    struct in_addr v4{};
    struct in6_addr v6{};
    return inet_pton(AF_INET, host.c_str(), &v4) == 1 ||
           inet_pton(AF_INET6, host.c_str(), &v6) == 1;
}

bool Url::isLoopbackHost() const {
    if (equalsI(host, "localhost")) return true;
    struct in_addr v4{};
    if (inet_pton(AF_INET, host.c_str(), &v4) == 1) {
        uint32_t addr = ntohl(v4.s_addr);
        return (addr >> 24) == 127;
    }
    struct in6_addr v6{};
    if (inet_pton(AF_INET6, host.c_str(), &v6) == 1) {
        return IN6_IS_ADDR_LOOPBACK(&v6);
    }
    return false;
}

std::string readFile(const std::string &path, bool *ok) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (ok) *ok = false;
        return {};
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    if (ok) *ok = true;
    return ss.str();
}

bool writeFileAtomic(const std::string &path, std::string_view data, int mode) {
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::string tmp = path + ".tmp." + std::to_string(getpid()) + "." + std::to_string(nowMs());
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, mode > 0 ? mode : 0644);
    if (fd < 0) return false;
    if (mode > 0) fchmod(fd, static_cast<mode_t>(mode));
    size_t written = 0;
    while (written < data.size()) {
        ssize_t n = write(fd, data.data() + written, data.size() - written);
        if (n < 0) {
            close(fd);
            unlink(tmp.c_str());
            return false;
        }
        written += static_cast<size_t>(n);
    }
    fsync(fd);
    close(fd);
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

bool ensureDir(const std::string &path) {
    if (path.empty()) return false;
    std::error_code ec;
    if (fs::is_directory(path, ec)) return true;
    return fs::create_directories(path, ec) || fs::is_directory(path, ec);
}

bool removeRecursive(const std::string &path) {
    std::error_code ec;
    if (!fs::exists(path, ec) && !fs::is_symlink(path, ec)) return true;
    fs::remove_all(path, ec);
    return !ec;
}

bool copyRecursive(const std::string &src, const std::string &dst) {
    std::error_code ec;
    fs::create_directories(dst, ec);
    if (ec) return false;
    for (const auto &entry : fs::recursive_directory_iterator(src, ec)) {
        if (ec) return false;
        auto rel = fs::relative(entry.path(), src, ec);
        if (ec) return false;
        auto target = fs::path(dst) / rel;
        if (entry.is_directory()) {
            fs::create_directories(target, ec);
        } else if (entry.is_symlink()) {
            auto linkTarget = fs::read_symlink(entry.path(), ec);
            if (!ec) {
                fs::remove(target, ec);
                fs::create_symlink(linkTarget, target, ec);
            }
        } else if (entry.is_regular_file()) {
            fs::create_directories(target.parent_path(), ec);
            fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
        }
        if (ec) return false;
    }
    return true;
}

bool fileExists(const std::string &path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

bool dirExists(const std::string &path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}

bool isExecutableFile(const std::string &path) {
    return fileExists(path) && access(path.c_str(), X_OK) == 0;
}

int64_t fileSize(const std::string &path) {
    std::error_code ec;
    auto s = fs::file_size(path, ec);
    return ec ? -1 : static_cast<int64_t>(s);
}

int64_t fileMtimeSec(const std::string &path) {
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return 0;
    return static_cast<int64_t>(st.st_mtime);
}

std::string executablePath() {
    char buf[4096];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len <= 0) return {};
    buf[len] = '\0';
    return std::string(buf, static_cast<size_t>(len));
}

std::string executableDir() {
    std::string p = executablePath();
    if (p.empty()) return ".";
    return fs::path(p).parent_path().string();
}

std::string tempDir() {
    const char *t = std::getenv("TMPDIR");
    return (t && *t) ? std::string(t) : "/tmp";
}

std::string envOr(const char *name, std::string_view fallback) {
    const char *v = std::getenv(name);
    return (v && *v) ? std::string(v) : std::string(fallback);
}

std::string cleanPath(const std::string &path) {
    if (path.empty()) return {};
    return fs::path(path).lexically_normal().string();
}

std::string safeFileName(std::string_view name, std::string_view fallback) {
    std::string out;
    for (unsigned char c : name) {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            out.push_back(' ');
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    out = simplified(out);
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    out = utf8Truncate(out, 120);
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    if (out.empty()) out = std::string(fallback);
    std::string lower = toLower(out);
    static const char *reserved[] = {"con", "prn", "aux", "nul",
                                     "com0", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
                                     "lpt0", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    for (const char *r : reserved) {
        if (lower == r) {
            out = "_" + out;
            break;
        }
    }
    return out;
}

std::string uniqueFilePath(const std::string &dir, const std::string &baseName, const std::string &ext) {
    std::string safe = safeFileName(baseName);
    std::string candidate = dir + "/" + safe + ext;
    int n = 2;
    while (fileExists(candidate) || dirExists(candidate)) {
        candidate = dir + "/" + safe + " (" + std::to_string(n++) + ")" + ext;
    }
    return candidate;
}

void openExternalUrl(const std::string &url) {
    if (url.empty()) return;
    GError *err = nullptr;
    if (!g_app_info_launch_default_for_uri(url.c_str(), nullptr, &err)) {
        if (err) g_error_free(err);
        gchar *argv[] = {const_cast<gchar *>("xdg-open"), const_cast<gchar *>(url.c_str()), nullptr};
        g_spawn_async(nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, nullptr);
    }
}

void openInFileManager(const std::string &dirPath) {
    ensureDir(dirPath);
    gchar *uri = g_filename_to_uri(dirPath.c_str(), nullptr, nullptr);
    if (uri) {
        openExternalUrl(uri);
        g_free(uri);
    }
}

void postToMain(std::function<void()> fn) {
    auto *heapFn = new std::function<void()>(std::move(fn));
    g_idle_add([](gpointer data) -> gboolean {
        auto *f = static_cast<std::function<void()> *>(data);
        (*f)();
        delete f;
        return G_SOURCE_REMOVE;
    }, heapFn);
}

unsigned int postAfterMs(unsigned int ms, std::function<void()> fn) {
    auto *heapFn = new std::function<void()>(std::move(fn));
    return g_timeout_add(ms, [](gpointer data) -> gboolean {
        auto *f = static_cast<std::function<void()> *>(data);
        (*f)();
        delete f;
        return G_SOURCE_REMOVE;
    }, heapFn);
}

unsigned int addRepeatingTimerMs(unsigned int ms, std::function<bool()> fn) {
    auto *heapFn = new std::function<bool()>(std::move(fn));
    return g_timeout_add_full(G_PRIORITY_DEFAULT, ms,
        [](gpointer data) -> gboolean {
            auto *f = static_cast<std::function<bool()> *>(data);
            return (*f)() ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
        },
        heapFn,
        [](gpointer data) {
            delete static_cast<std::function<bool()> *>(data);
        });
}

void cancelTimer(unsigned int &id) {
    if (id != 0) {
        g_source_remove(id);
        id = 0;
    }
}

bool isPortAvailable(int port, bool checkUdp) {
    auto tryBind = [&](int type) -> bool {
        int fd = socket(AF_INET, type, 0);
        if (fd < 0) return false;
        int opt = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(static_cast<uint16_t>(port));
        bool ok = bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0;
        close(fd);
        return ok;
    };
    if (!tryBind(SOCK_STREAM)) return false;
    if (checkUdp && !tryBind(SOCK_DGRAM)) return false;
    return true;
}

int pickFreePort(int preferred, bool checkUdp) {
    if (preferred > 0 && isPortAvailable(preferred, checkUdp)) return preferred;
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<int> dist(20000, 32767);
    for (int i = 0; i < 100; ++i) {
        int p = dist(gen);
        if (isPortAvailable(p, checkUdp)) return p;
    }
    return preferred;
}

} // namespace Util
