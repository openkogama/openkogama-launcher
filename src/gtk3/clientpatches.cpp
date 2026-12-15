#include "clientpatches.h"
#include "gameruntime.h"
#include "paths.h"
#include "serverfeatures.h"
#include "settings.h"
#include "singleinstance.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/process.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <arpa/inet.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <netdb.h>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

constexpr int ContentTimeoutMs = 3000;
constexpr int PatchTimeoutMs = 60000;
constexpr int NothingToChange = 3;
constexpr uint32_t CompressionMask = 0x3F;
constexpr size_t MaxCacheName = 100;
constexpr int ProbeAttempts = 3;
constexpr int ProbeWaitMs = 700;
constexpr uint16_t PeMachine64 = 0x8664;

constexpr const char *ModLoader = "okmod.dll";
constexpr const char *ScriptsMod = "scripts.dll";
constexpr const char *ModShim = "OkModShim.dll";
constexpr const char *Narrow = "x86";
constexpr const char *ShimReference = "OkModShim";
constexpr const char *UdpProbe = "OKUDP?";
constexpr const char *AppliedPrefix = "client fix: applied ";
constexpr const char *ThemesUnchanged = "themes unchanged";

uint16_t readLeU16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (uint16_t(p[1]) << 8)); }
uint32_t readLeU32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
int32_t readLeI32(const uint8_t *p) { return static_cast<int32_t>(readLeU32(p)); }
uint64_t readLeU64(const uint8_t *p) {
    return uint64_t(readLeU32(p)) | (uint64_t(readLeU32(p + 4)) << 32);
}
uint16_t readBeU16(const uint8_t *p) { return static_cast<uint16_t>((uint16_t(p[0]) << 8) | p[1]); }
uint32_t readBeU32(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
uint64_t readBeU64(const uint8_t *p) {
    return (uint64_t(readBeU32(p)) << 32) | uint64_t(readBeU32(p + 4));
}

bool replaceFile(const std::string &from, const std::string &to) {
    std::string tmp = to + ".tmp";
    std::error_code ec;
    fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    fs::remove(to, ec);
    ec.clear();
    fs::rename(tmp, to, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

std::string findDataDir(const std::string &instancePath) {
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(instancePath, ec)) {
        if (entry.is_directory() && Util::endsWith(entry.path().filename().string(), "_Data")) {
            return entry.path().string();
        }
    }
    return {};
}

// --- Unity SerializedFile PlayerSettings resizableWindow patcher ---

struct PlayerSettingsSlice {
    std::string unityVersion;
    size_t offset = 0;
    size_t size = 0;
};

std::optional<PlayerSettingsSlice> findPlayerSettings(const std::string &raw) {
    const auto *b = reinterpret_cast<const uint8_t *>(raw.data());
    const size_t n = raw.size();
    if (n < 20) return std::nullopt;

    uint32_t format = readBeU32(b + 8);
    if (format < 9 || format > 30) return std::nullopt;

    size_t dataOffset = 0;
    bool bigEndian = false;
    size_t pos = 0;
    if (format >= 22) {
        if (n < 48) return std::nullopt;
        dataOffset = static_cast<size_t>(readBeU64(b + 32));
        bigEndian = b[40] != 0;
        pos = 48;
    } else {
        dataOffset = static_cast<size_t>(readBeU32(b + 12));
        bigEndian = b[16] != 0;
        pos = 20;
    }

    auto u16 = [&](size_t off) { return bigEndian ? readBeU16(b + off) : readLeU16(b + off); };
    auto u32 = [&](size_t off) { return bigEndian ? readBeU32(b + off) : readLeU32(b + off); };
    auto i32 = [&](size_t off) { return static_cast<int32_t>(u32(off)); };
    auto u64 = [&](size_t off) { return bigEndian ? readBeU64(b + off) : readLeU64(b + off); };

    // NUL-terminated unityVersion (1..64)
    size_t nul = pos;
    while (nul < n && nul - pos <= 64 && b[nul] != 0) ++nul;
    if (nul == pos || nul >= n || nul - pos > 64) return std::nullopt;
    std::string unityVer(reinterpret_cast<const char *>(b + pos), nul - pos);
    pos = nul + 1;

    if (pos + 4 > n) return std::nullopt;
    pos += 4; // targetPlatform

    bool enableTypeTree = true;
    if (format >= 13) {
        if (pos + 1 > n) return std::nullopt;
        enableTypeTree = b[pos++] != 0;
    }

    if (pos + 4 > n) return std::nullopt;
    int32_t typeCount = i32(pos);
    pos += 4;
    if (typeCount < 0 || typeCount > 100000) return std::nullopt;

    std::vector<int32_t> typeClassIds;
    typeClassIds.reserve(static_cast<size_t>(typeCount));
    for (int32_t i = 0; i < typeCount; ++i) {
        if (pos + 4 > n) return std::nullopt;
        int32_t classId = i32(pos);
        pos += 4;
        typeClassIds.push_back(classId);

        if (format >= 16) {
            if (pos + 1 > n) return std::nullopt;
            pos += 1;
        }
        if (format >= 17) {
            if (pos + 2 > n) return std::nullopt;
            pos += 2;
        }
        if (format >= 13) {
            if ((format < 16 && classId < 0) || (format >= 16 && classId == 114)) {
                if (pos + 16 > n) return std::nullopt;
                pos += 16;
            }
            if (pos + 16 > n) return std::nullopt;
            pos += 16;
        }
        if (enableTypeTree) {
            if (pos + 8 > n) return std::nullopt;
            uint32_t nodeCount = u32(pos);
            uint32_t strBufSize = u32(pos + 4);
            pos += 8;
            size_t nodeBytes = static_cast<size_t>(nodeCount) * (format >= 19 ? 32u : 24u);
            if (pos + nodeBytes + strBufSize > n) return std::nullopt;
            pos += nodeBytes + strBufSize;
            if (format >= 21) {
                if (pos + 4 > n) return std::nullopt;
                uint32_t depCount = u32(pos);
                pos += 4;
                if (pos + static_cast<size_t>(depCount) * 4 > n) return std::nullopt;
                pos += static_cast<size_t>(depCount) * 4;
            }
        }
    }

    if (pos + 4 > n) return std::nullopt;
    int32_t objectCount = i32(pos);
    pos += 4;
    if (objectCount < 0 || objectCount > 1000000) return std::nullopt;

    for (int32_t i = 0; i < objectCount; ++i) {
        if (format >= 14) {
            pos = (pos + 3) & ~size_t(3);
            if (pos + 8 > n) return std::nullopt;
            pos += 8;
        } else {
            if (pos + 4 > n) return std::nullopt;
            pos += 4;
        }

        size_t byteStart = 0;
        if (format >= 22) {
            if (pos + 8 > n) return std::nullopt;
            byteStart = static_cast<size_t>(u64(pos));
            pos += 8;
        } else {
            if (pos + 4 > n) return std::nullopt;
            byteStart = static_cast<size_t>(u32(pos));
            pos += 4;
        }

        if (pos + 8 > n) return std::nullopt;
        uint32_t byteSize = u32(pos);
        int32_t typeId = i32(pos + 4);
        pos += 8;

        int32_t classId = -1;
        if (format < 16) {
            if (pos + 4 > n) return std::nullopt;
            classId = static_cast<int32_t>(u16(pos));
            pos += 4;
        } else {
            if (typeId >= 0 && static_cast<size_t>(typeId) < typeClassIds.size()) {
                classId = typeClassIds[static_cast<size_t>(typeId)];
            }
        }

        if (format == 15 || format == 16) {
            if (pos + 1 > n) return std::nullopt;
            pos += 1;
        }

        if (classId == 129) {
            size_t absOff = dataOffset + byteStart;
            if (absOff + byteSize <= n) {
                return PlayerSettingsSlice{unityVer, absOff, byteSize};
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<size_t> findResizableWindowOffset(const std::string &raw, const PlayerSettingsSlice &ps) {
    Util::Version v = Util::Version::parse(ps.unityVersion);
    if (v.segments.size() < 2) return std::nullopt;
    int major = v.segments[0];
    int minor = v.segments[1];
    int patch = v.segments.size() >= 3 ? v.segments[2] : 0;

    int rwDelta = -1, drdDelta = -1, catDelta = -1;
    if (major == 5 && minor >= 1 && minor <= 3) {
        rwDelta = (minor == 3 && patch >= 8) ? 35 : 34;
        drdDelta = 12;
        catDelta = -1;
    } else if (major == 5 && minor == 4) {
        rwDelta = 39; drdDelta = 16; catDelta = -1;
    } else if (major == 5 && minor == 5) {
        rwDelta = 38; drdDelta = 16; catDelta = -1;
    } else if (major == 5 && minor == 6) {
        rwDelta = 38; drdDelta = 16; catDelta = 40;
    } else if (major == 2017 || (major == 2018 && minor >= 2 && minor <= 3)) {
        rwDelta = 49; drdDelta = 12; catDelta = 52;
    } else if (major == 2018 && minor == 4) {
        rwDelta = 45; drdDelta = 8; catDelta = 48;
    } else if (major >= 2019 && major <= 2021) {
        rwDelta = 70; drdDelta = -1; catDelta = 72;
    } else if (major == 2022) {
        rwDelta = 67; drdDelta = -1; catDelta = 72;
    } else {
        return std::nullopt;
    }

    const auto *base = reinterpret_cast<const uint8_t *>(raw.data() + ps.offset);
    const size_t sz = ps.size;
    std::optional<size_t> match;

    for (size_t anchor = 64; anchor + 8 <= sz; anchor += 4) {
        bool allFF = true;
        for (size_t k = 0; k < 8; ++k) {
            if (base[anchor + k] != 0xFF) { allFF = false; break; }
        }
        if (!allFF) continue;

        if (anchor + static_cast<size_t>(rwDelta) + 2 > sz) continue;
        if (drdDelta >= 0) {
            if (anchor + static_cast<size_t>(drdDelta) + 4 > sz) continue;
            int32_t drd = readLeI32(base + anchor + drdDelta);
            if (drd < 0 || drd > 2) continue;
        }
        if (base[anchor + rwDelta - 1] > 1 || base[anchor + rwDelta] > 1 || base[anchor + rwDelta + 1] > 1) {
            continue;
        }
        if (catDelta >= 0) {
            if (anchor + static_cast<size_t>(catDelta) + 4 > sz) continue;
            bool padZero = true;
            for (int p = rwDelta + 2; p < catDelta; ++p) {
                if (base[anchor + p] != 0) { padZero = false; break; }
            }
            if (!padZero) continue;
            uint32_t catLen = readLeU32(base + anchor + catDelta);
            if (catLen > 64 || anchor + static_cast<size_t>(catDelta) + 4 + catLen > sz) continue;
            bool printable = true;
            for (uint32_t c = 0; c < catLen; ++c) {
                uint8_t ch = base[anchor + catDelta + 4 + c];
                if (ch < 0x20 || ch > 0x7E) { printable = false; break; }
            }
            if (!printable) continue;
        }

        if (match.has_value()) return std::nullopt; // Ambiguous
        match = ps.offset + anchor + static_cast<size_t>(rwDelta);
    }
    return match;
}

void oneWindowLock(const std::string &dataDir, bool open, std::vector<std::string> &notes) {
    if (dataDir.empty()) return;
    std::string cfg = dataDir + "/boot.config";
    if (!Util::fileExists(cfg)) return;
    std::string backup = cfg + ".original";

    if (!open) {
        if (Util::fileExists(backup) && replaceFile(backup, cfg)) {
            unlink(backup.c_str());
            notes.push_back("put the original boot.config back");
        }
        return;
    }

    bool ok = false;
    std::string raw = Util::readFile(cfg, &ok);
    if (!ok) return;
    std::vector<std::string> kept;
    bool removed = false;
    for (const auto &line : Util::split(raw, '\n', false)) {
        if (Util::startsWith(Util::trim(line), "single-instance=")) {
            removed = true;
            continue;
        }
        kept.push_back(line);
    }
    if (!removed) return;
    if (!Util::fileExists(backup)) replaceFile(cfg, backup);
    if (Util::writeFileAtomic(cfg, Util::join(kept, "\n"))) {
        notes.push_back("took the one window lock out of boot.config");
    }
}

void applyResizableWindow(const std::string &dataDir, bool enabled, std::vector<std::string> &notes) {
    std::string target = dataDir + "/globalgamemanagers";
    if (!Util::fileExists(target)) target = dataDir + "/mainData";
    if (!Util::fileExists(target)) return;
    std::string backup = target + ".original";

    if (!enabled) {
        if (Util::fileExists(backup)) {
            if (replaceFile(backup, target)) {
                unlink(backup.c_str());
            }
        }
        return;
    }

    std::string srcPath = Util::fileExists(backup) ? backup : target;
    bool ok = false;
    std::string raw = Util::readFile(srcPath, &ok);
    if (!ok || raw.empty()) return;

    auto ps = findPlayerSettings(raw);
    if (!ps) return;
    auto off = findResizableWindowOffset(raw, *ps);
    if (!off) return;

    if (static_cast<uint8_t>(raw[*off]) == 1) {
        return; // Already resizable
    }

    if (!Util::fileExists(backup)) {
        replaceFile(target, backup);
    }
    raw[*off] = 1;
    if (Util::writeFileAtomic(target, raw)) {
        notes.push_back("enabled resizable window");
    }
}

// Unity 2018.x Windows bug: WM_SIZE(SIZE_MAXIMIZED) calls SetFullScreenMode(MaximizedWindow),
// which Windows does not support and immediately falls back to FullScreenWindow (fullscreen).
// Skipping that branch lets WM_SIZE fall through to normal windowed resize, while pressing F
// or choosing Fullscreen in the ESC menu still toggles fullscreen normally.
std::optional<size_t> findMaximizeFullscreenJump(const std::string &raw) {
    constexpr std::string_view Marker = "MaximizedWindow is not currently supported on Windows";
    if (raw.find(Marker) == std::string::npos) return std::nullopt;

    const auto *b = reinterpret_cast<const uint8_t *>(raw.data());
    const size_t n = raw.size();
    std::optional<size_t> match;

    for (size_t i = 0; i + 40 < n; ++i) {
        size_t p = i;
        bool rex = false;
        if (b[p] == 0x41) { rex = true; ++p; }
        // cmp r32, 1  (83 f8..ff 01)
        if (b[p] != 0x83 || (b[p + 1] & 0xF8) != 0xF8 || b[p + 2] != 0x01) continue;
        uint8_t regModRm = b[p + 1];
        p += 3;
        // jne +rel8 (75 0c or 75 09)
        if (b[p] != 0x75) continue;
        uint8_t skipMin = b[p + 1];
        if (skipMin != 0x0C && skipMin != 0x09) continue;
        p += 2;
        // mov byte ptr [g_WasMinimized], 1  (c6 05 <disp32> 01)
        if (b[p] != 0xC6 || b[p + 1] != 0x05 || b[p + 6] != 0x01) continue;
        p += 7;
        // jmp exit (e9 <rel32> for skipMin==0x0c, or eb <rel8> for skipMin==0x09)
        if (skipMin == 0x0C) {
            if (b[p] != 0xE9) continue;
            p += 5;
        } else {
            if (b[p] != 0xEB) continue;
            p += 2;
        }
        if (p + 20 > n) continue;
        // cmp <same reg>, 2  ([41] 83 <regModRm> 02)
        if (rex) {
            if (b[p] != 0x41) continue;
            ++p;
        }
        if (b[p] != 0x83 || b[p + 1] != regModRm || b[p + 2] != 0x02) continue;
        p += 3;
        // jne +rel8  (75 <0x0e..0x28>) -> this is the jump to patch (0x75 -> 0xEB)
        size_t jumpOff = p;
        if (b[p] != 0x75 || b[p + 1] < 0x0E || b[p + 1] > 0x28) continue;
        p += 2;
        // call GetScreenManager (e8 <rel32>)
        if (b[p] != 0xE8) continue;
        p += 5;
        // test eax/rax, eax; je +rel8
        bool testOk = (b[p] == 0x85 && b[p + 1] == 0xC0 && b[p + 2] == 0x74) ||
                      (b[p] == 0x48 && b[p + 1] == 0x85 && b[p + 2] == 0xC0 && b[p + 3] == 0x74);
        if (!testOk) continue;

        if (match.has_value()) return std::nullopt; // Ambiguous
        match = jumpOff;
    }
    return match;
}

void applyMaximizeWindowFix(const std::string &instancePath, bool enabled, std::vector<std::string> &notes) {
    std::string target = instancePath + "/UnityPlayer.dll";
    if (!Util::fileExists(target)) target = instancePath + "/kogama.exe";
    if (!Util::fileExists(target)) target = instancePath + "/KoGaMa.exe";
    if (!Util::fileExists(target)) return;
    std::string backup = target + ".original";

    if (!enabled) {
        if (Util::fileExists(backup)) {
            if (replaceFile(backup, target)) {
                unlink(backup.c_str());
            }
        }
        return;
    }

    std::string srcPath = Util::fileExists(backup) ? backup : target;
    bool ok = false;
    std::string raw = Util::readFile(srcPath, &ok);
    if (!ok || raw.empty()) return;

    auto off = findMaximizeFullscreenJump(raw);
    if (!off) return;

    // Fast path: already patched
    if (Util::fileExists(backup)) {
        std::ifstream cur(target, std::ios::binary);
        if (cur) {
            cur.seekg(static_cast<std::streamoff>(*off));
            char byte = 0;
            if (cur.read(&byte, 1) && static_cast<uint8_t>(byte) == 0xEB) {
                notes.push_back("maximize stays windowed instead of switching to fullscreen");
                return;
            }
        }
    } else if (!replaceFile(target, backup)) {
        return;
    }

    raw[*off] = static_cast<char>(0xEB); // jne -> jmp
    if (Util::writeFileAtomic(target, raw)) {
        notes.push_back("maximize stays windowed instead of switching to fullscreen");
    }
}

bool unityFsPatched(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char buf[128] = {};
    f.read(buf, sizeof(buf));
    size_t n = static_cast<size_t>(f.gcount());
    size_t at = 0;
    auto skipNul = [&]() -> bool {
        while (at < n && buf[at] != '\0') ++at;
        if (at >= n) return false;
        ++at;
        return true;
    };
    if (!skipNul()) return false;
    at += 4;
    if (!skipNul()) return false;
    if (!skipNul()) return false;
    if (at + 20 > n) return false;
    uint32_t flags = readBeU32(reinterpret_cast<const uint8_t *>(buf + at + 16));
    return (flags & CompressionMask) == 0;
}

bool is64BitPe(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    uint8_t buf[4096] = {};
    f.read(reinterpret_cast<char *>(buf), sizeof(buf));
    size_t n = static_cast<size_t>(f.gcount());
    if (n < 0x40) return false;
    int32_t pe = readLeI32(buf + 0x3C);
    if (pe <= 0 || static_cast<size_t>(pe) + 6 > n) return false;
    return readLeU16(buf + pe + 4) == PeMachine64;
}

ChildProcess::SyncResult runServerTool(const std::vector<std::string> &args, const std::string &stdinData = {}) {
    ChildProcess proc;
    proc.setProgram(GameRuntime::serverProgram());
    proc.setArguments(args);
    proc.setWorkingDirectory(Paths::serverData());
    proc.setMergeChannels(true);
    GameRuntime::prepare(&proc);
    return proc.runSync(PatchTimeoutMs, stdinData);
}

bool udpReaches(const std::string &serverUrl, int port) {
    if (port <= 0) return true;
    Util::Url u = Util::Url::parse(serverUrl);
    if (!u.valid || u.host.empty()) return true;

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *res = nullptr;
    std::string portStr = std::to_string(port);
    if (getaddrinfo(u.host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
        return true;
    }

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return true;
    }

    bool reached = false;
    for (int attempt = 0; attempt < ProbeAttempts && !reached; ++attempt) {
        sendto(fd, UdpProbe, std::strlen(UdpProbe), 0, res->ai_addr, res->ai_addrlen);
        pollfd pfd{fd, POLLIN, 0};
        if (poll(&pfd, 1, ProbeWaitMs) > 0 && (pfd.revents & POLLIN)) {
            char buf[64] = {};
            ssize_t r = recvfrom(fd, buf, sizeof(buf), 0, nullptr, nullptr);
            if (r == static_cast<ssize_t>(std::strlen(UdpProbe)) &&
                std::memcmp(buf, UdpProbe, std::strlen(UdpProbe)) == 0) {
                reached = true;
            }
        }
    }
    close(fd);
    freeaddrinfo(res);
    return reached;
}

void dropReplacedBundles(const std::string &dataDir, const std::vector<std::string> &replaced) {
    bool ok = false;
    std::string appInfo = Util::readFile(dataDir + "/app.info", &ok);
    if (!ok) return;
    auto lines = Util::split(appInfo, '\n', false);
    if (lines.size() < 2) return;
    std::string company = Util::trim(lines[0]);
    std::string product = Util::trim(lines[1]);
    if (company.empty() || product.empty()) return;

    std::string cacheDir = GameRuntime::gameHome() + "/AppData/LocalLow/Unity/" + company + "_" + product;
    std::string statePath = Paths::data() + "/replaced-bundles.json";

    auto validName = [](const std::string &name) {
        if (name.empty() || name.size() > MaxCacheName || name[0] == '.') return false;
        return name.find('/') == std::string::npos && name.find('\\') == std::string::npos &&
               name.find(':') == std::string::npos;
    };

    std::set<std::string> toDrop;
    bool prevOk = false;
    auto prevJson = nlohmann::json::parse(Util::readFile(statePath, &prevOk), nullptr, false);
    if (prevJson.is_array()) {
        for (const auto &v : prevJson) {
            if (v.is_string() && validName(v.get<std::string>())) toDrop.insert(v.get<std::string>());
        }
    }
    nlohmann::json currentArr = nlohmann::json::array();
    for (const auto &name : replaced) {
        if (validName(name)) {
            toDrop.insert(name);
            currentArr.push_back(name);
        }
    }
    for (const auto &name : toDrop) {
        Util::removeRecursive(cacheDir + "/" + name);
    }
    Util::writeFileAtomic(statePath, currentArr.dump());
}

void fixCodeFile(const std::string &file, const std::vector<std::string> &fixes,
                 std::vector<std::string> &applied, std::vector<std::string> &notes) {
    if (!Util::fileExists(file)) return;
    std::string backup = file + ".original";

    if (fixes.empty()) {
        if (Util::fileExists(backup)) {
            if (replaceFile(backup, file)) unlink(backup.c_str());
        }
        return;
    }

    bool freshBackup = false;
    if (!Util::fileExists(backup)) {
        if (!replaceFile(file, backup)) return;
        freshBackup = true;
    }

    std::vector<std::string> args = {"client", "fix", backup, file};
    for (const auto &f : fixes) args.push_back(f);
    auto res = runServerTool(args);

    if (res.started && !res.timedOut && res.exitCode == NothingToChange) {
        if (!freshBackup) replaceFile(backup, file);
        unlink(backup.c_str());
        return;
    }

    if (!res.started || res.timedOut || res.exitCode != 0) {
        replaceFile(backup, file);
        if (freshBackup) unlink(backup.c_str());
        return;
    }

    for (const auto &line : Util::split(res.output, '\n', true)) {
        std::string t = Util::trim(line);
        if (Util::startsWith(t, AppliedPrefix)) {
            std::string rest = Util::trim(t.substr(std::strlen(AppliedPrefix)));
            for (const auto &tok : Util::split(rest, ',', true)) {
                std::string id = Util::trim(tok);
                if (!id.empty()) applied.push_back(id);
            }
            notes.push_back(t);
        }
    }
}

std::string bundledBinary(const std::string &name, bool wide) {
    return wide ? (Paths::server() + "/" + name) : (Paths::server() + "/" + Narrow + "/" + name);
}

std::vector<std::string> ownMods(bool wide) {
    std::vector<std::string> out;
    std::string dir = Paths::mods();
    if (!Util::dirExists(dir)) return out;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        if (!Util::endsWithI(entry.path().filename().string(), ".dll")) continue;
        if (is64BitPe(entry.path().string()) == wide) {
            out.push_back(entry.path().string());
        }
    }
    return out;
}

bool fileContainsBytes(const std::string &path, std::string_view needle) {
    bool ok = false;
    std::string content = Util::readFile(path, &ok);
    return ok && content.find(needle) != std::string::npos;
}

void stageMods(const std::string &instancePath, const std::string &targetBin,
               bool on, bool wide, bool includeScripts) {
    std::string modsDir = instancePath + "/mods";
    if (!on) {
        bool stillLoaded = fileContainsBytes(targetBin, std::string_view("okmod.dll\0", 10)) ||
                           fileContainsBytes(targetBin, ShimReference);
        if (!stillLoaded) {
            unlink((instancePath + "/" + ModLoader).c_str());
            Util::removeRecursive(modsDir);
        }
        return;
    }

    Util::ensureDir(modsDir);
    std::set<std::string> keptLower;
    bool userHasScripts = false;

    for (const auto &src : ownMods(wide)) {
        std::string name = fs::path(src).filename().string();
        std::string lower = Util::toLower(name);
        if (lower == ScriptsMod) userHasScripts = true;
        replaceFile(src, modsDir + "/" + name);
        keptLower.insert(lower);
    }

    if (includeScripts && !userHasScripts) {
        std::string bundledScripts = bundledBinary(ScriptsMod, wide);
        if (Util::fileExists(bundledScripts)) {
            replaceFile(bundledScripts, modsDir + "/" + ScriptsMod);
            keptLower.insert(ScriptsMod);
        }
    }

    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(modsDir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().string();
        if (!Util::endsWithI(name, ".dll")) continue;
        if (!keptLower.count(Util::toLower(name))) {
            fs::remove(entry.path(), ec);
        }
    }
}

} // namespace

namespace ClientPatches {

std::vector<ClientPatch> all() {
    return {
        {"several-windows", I18n::tr("ClientPatches", "Several game windows"),
         I18n::tr("ClientPatches", "Allow opening more than one game window at a time and remove the single-instance lock from boot.config.")},
        {"resizable-window", I18n::tr("ClientPatches", "Resizable and maximizable window"),
         I18n::tr("ClientPatches", "Allow resizing and maximizing older KoGaMa game windows.")},
        {"sound-emitter-list", I18n::tr("ClientPatches", "Server sounds in the Sound Emitter list"),
         I18n::tr("ClientPatches", "Add custom server sounds to the in-game Sound Emitter list.")},
        {"server-themes", I18n::tr("ClientPatches", "Server themes"),
         I18n::tr("ClientPatches", "Allow servers to provide custom skybox themes.")},
        {"fresh-bundles", I18n::tr("ClientPatches", "Fresh copies of replaced bundles"),
         I18n::tr("ClientPatches", "Clear cached Unity bundles replaced by the server.")},
        {"colossus-laser", I18n::tr("ClientPatches", "Colossus laser fix"),
         I18n::tr("ClientPatches", "Fix the Colossus laser effect in older versions.")},
        {"world-switch", I18n::tr("ClientPatches", "World switching"),
         I18n::tr("ClientPatches", "Allow servers to switch between worlds seamlessly.")},
        {"tcp", I18n::tr("ClientPatches", "TCP when UDP is blocked"),
         I18n::tr("ClientPatches", "Fall back to TCP if UDP traffic to the server is blocked.")},
        {"teleport", I18n::tr("ClientPatches", "Server teleport"),
         I18n::tr("ClientPatches", "Allow servers to teleport players.")},
        {"camera", I18n::tr("ClientPatches", "Camera fix"),
         I18n::tr("ClientPatches", "Fix camera issues on newer systems.")},
        {"low-latency", I18n::tr("ClientPatches", "Low latency"),
         I18n::tr("ClientPatches", "Other players show up 150 ms behind instead of 600 ms (when supported by the server).")},
        {"use-icon", I18n::tr("ClientPatches", "E icon fix"),
         I18n::tr("ClientPatches", "The game no longer closes when it hides the E icon of an interface that is gone.")},
        {"mods", I18n::tr("ClientPatches", "Mods"),
         I18n::tr("ClientPatches", "Load mods and server scripts.")},
    };
}

std::vector<std::string> apply(const std::string &instancePath,
                               const std::string &serverUrl,
                               const std::string &clientVersion,
                               const std::optional<std::vector<std::string>> &features,
                               std::vector<std::string> *active,
                               std::string *themes,
                               bool tunneled) {
    std::vector<std::string> notes;
    std::vector<std::string> applied;
    if (themes) themes->clear();

    std::string dataDir = findDataDir(instancePath);
    oneWindowLock(dataDir, Settings::clientPatch("several-windows"), notes);
    if (Settings::clientPatch("several-windows")) {
        SingleInstance::release(Paths::instances());
    }

    if (!dataDir.empty()) {
        applyResizableWindow(dataDir, Settings::clientPatch("resizable-window"), notes);
    }
    applyMaximizeWindowFix(instancePath, Settings::clientPatch("resizable-window"), notes);

    // Fetch server content manifest if needed
    bool wantSounds = Settings::clientPatch("sound-emitter-list");
    bool wantThemes = Settings::clientPatch("server-themes");
    bool wantFresh = Settings::clientPatch("fresh-bundles");

    nlohmann::json served = nlohmann::json::object();
    if ((wantSounds || wantThemes || wantFresh) && ServerFeatures::allows(features, "content")) {
        HttpRequest req;
        req.method = "GET";
        req.url = serverUrl + "/api/content?client=" + Util::urlEncode(clientVersion);
        req.timeoutMs = ContentTimeoutMs;
        req.followRedirects = false;
        HttpResponse res = Http::sync(req);
        if (res.ok()) {
            auto j = nlohmann::json::parse(res.body, nullptr, false);
            if (j.is_object()) served = std::move(j);
        }
    }

    if (wantFresh && !dataDir.empty()) {
        std::vector<std::string> replaced;
        if (served.contains("replaced") && served["replaced"].is_array()) {
            for (const auto &v : served["replaced"]) {
                if (v.is_string()) replaced.push_back(v.get<std::string>());
            }
        }
        dropReplacedBundles(dataDir, replaced);
    }

    // Patch data.unity3d or sharedassets0.assets for sounds/themes
    bool themed = false;
    if (!dataDir.empty() && GameRuntime::hasServer()) {
        std::string dataFile = dataDir + "/data.unity3d";
        bool isUnity3d = Util::fileExists(dataFile);
        if (!isUnity3d) dataFile = dataDir + "/sharedassets0.assets";

        if (Util::fileExists(dataFile)) {
            std::string backup = dataFile + ".original";
            nlohmann::json soundsArr = (isUnity3d && wantSounds && served.contains("sounds") && served["sounds"].is_array())
                                           ? served["sounds"]
                                           : nlohmann::json::array();
            nlohmann::json themesArr = (wantThemes && served.contains("themes") && served["themes"].is_array())
                                           ? served["themes"]
                                           : nlohmann::json::array();

            if (isUnity3d && Util::fileExists(backup) && !unityFsPatched(dataFile) &&
                Util::fileSize(dataFile) != Util::fileSize(backup)) {
                unlink(backup.c_str());
            }

            if (soundsArr.empty() && themesArr.empty()) {
                if (Util::fileExists(backup)) {
                    if (replaceFile(backup, dataFile)) unlink(backup.c_str());
                }
            } else {
                bool fresh = false;
                if (!Util::fileExists(backup)) {
                    if (replaceFile(dataFile, backup)) fresh = true;
                }
                if (Util::fileExists(backup)) {
                    nlohmann::json payload = {{"sounds", soundsArr}, {"themes", themesArr}};
                    auto res = runServerTool({"client", "patch", backup, "-", dataFile}, payload.dump());
                    if (res.started && !res.timedOut && res.exitCode == 0) {
                        themed = !themesArr.empty() && res.output.find(ThemesUnchanged) == std::string::npos;
                        if (themed) applied.push_back("themes");
                    } else {
                        replaceFile(backup, dataFile);
                        if (fresh || res.exitCode == NothingToChange) unlink(backup.c_str());
                    }
                }
            }
        }
    }
    if (themed && themes && served.contains("themesVersion") && served["themesVersion"].is_string()) {
        *themes = served["themesVersion"].get<std::string>();
    }

    // Code patches (Managed & IL2CPP)
    bool needTcp = !tunneled && Settings::clientPatch("tcp") && features &&
                   std::find(features->begin(), features->end(), "tcp") != features->end() &&
                   !udpReaches(serverUrl, ServerFeatures::udpPort(serverUrl));

    std::string nativeBin = instancePath + "/GameAssembly.dll";
    bool hasNative = Util::fileExists(nativeBin);
    std::string managedBin = dataDir.empty() ? std::string{} : (dataDir + "/Managed/Assembly-CSharp.dll");
    bool modsEnabled = Settings::clientPatch("mods");

    auto serverHasScripts = [&](bool wide) {
        return features &&
               std::find(features->begin(), features->end(), "scripts") != features->end() &&
               Util::fileExists(bundledBinary(ScriptsMod, wide));
    };

    bool wantLowLatency = Settings::clientPatch("low-latency") && features &&
                          std::find(features->begin(), features->end(), "low-latency") != features->end();

    if (hasNative) {
        bool wide = is64BitPe(nativeBin);
        std::vector<std::string> fixes;
        if (Settings::clientPatch("world-switch")) fixes.push_back("world-switch");
        if (needTcp) fixes.push_back("tcp");
        if (Settings::clientPatch("teleport")) fixes.push_back("teleport");
        if (wantLowLatency) fixes.push_back("low-latency");
        if (Settings::clientPatch("use-icon")) fixes.push_back("use-icon");

        bool wantScripts = serverHasScripts(wide);
        bool wantMods = modsEnabled && (!ownMods(wide).empty() || wantScripts);
        if (wantMods) {
            std::string loaderSrc = bundledBinary(ModLoader, wide);
            if (Util::fileExists(loaderSrc) && replaceFile(loaderSrc, instancePath + "/" + ModLoader)) {
                fixes.push_back("mods");
            } else {
                wantMods = false;
            }
        }
        fixCodeFile(nativeBin, fixes, applied, notes);
        stageMods(instancePath, nativeBin, wantMods, wide, wantScripts);
    } else if (!managedBin.empty() && Util::fileExists(managedBin)) {
        std::vector<std::string> fixes;
        if (Settings::clientPatch("colossus-laser")) fixes.push_back("colossus-laser");
        if (Settings::clientPatch("world-switch")) fixes.push_back("world-switch");
        if (needTcp) fixes.push_back("tcp");
        if (Settings::clientPatch("teleport")) fixes.push_back("teleport");
        if (Settings::clientPatch("camera")) fixes.push_back("camera");
        if (wantLowLatency) fixes.push_back("low-latency");
        if (Settings::clientPatch("use-icon")) fixes.push_back("use-icon");

        bool wantScripts = serverHasScripts(false);
        bool wantMods = modsEnabled && (!ownMods(false).empty() || wantScripts);
        if (wantMods) {
            std::string loaderSrc = bundledBinary(ModLoader, false);
            std::string shimSrc = Paths::server() + "/" + ModShim;
            std::string shimDst = fs::path(managedBin).parent_path().string() + "/" + ModShim;
            if (Util::fileExists(loaderSrc) && Util::fileExists(shimSrc) &&
                replaceFile(loaderSrc, instancePath + "/" + ModLoader) &&
                replaceFile(shimSrc, shimDst)) {
                fixes.push_back("mods");
            } else {
                wantMods = false;
            }
        }
        fixCodeFile(managedBin, fixes, applied, notes);
        stageMods(instancePath, managedBin, wantMods, false, wantScripts);
    }

    if (active) *active = std::move(applied);
    return notes;
}

std::vector<std::string> applyWeb(const std::string &file) {
    std::vector<std::string> notes;
    std::vector<std::string> applied;
    std::vector<std::string> fixes;
    if (Settings::clientPatch("colossus-laser")) fixes.push_back("colossus-laser");
    if (Settings::clientPatch("world-switch")) fixes.push_back("world-switch");
    if (Settings::clientPatch("teleport")) fixes.push_back("teleport");
    if (Settings::clientPatch("camera")) fixes.push_back("camera");
    if (Settings::clientPatch("use-icon")) fixes.push_back("use-icon");
    fixCodeFile(file, fixes, applied, notes);
    return notes;
}

} // namespace ClientPatches
