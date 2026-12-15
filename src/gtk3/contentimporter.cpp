#include "contentimporter.h"
#include "paths.h"
#include "core/i18n.h"
#include "core/jsonutil.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstring>

namespace {

constexpr int RequestTimeoutMs = 60000;
constexpr int64_t MaxMapDownload = 256LL * 1024 * 1024;
constexpr size_t MaxUnpacked = 64ULL * 1024 * 1024;
constexpr const char *BoneNames[8] = {
    "Head", "Torso", "LArm", "RArm", "LUpLeg", "LLowLeg", "RUpLeg", "RLowLeg"
};

uint16_t readBeU16(const uint8_t *p) {
    return static_cast<uint16_t>((uint16_t(p[0]) << 8) | p[1]);
}

uint32_t readBeU32(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

int32_t readBeI32(const uint8_t *p) {
    return static_cast<int32_t>(readBeU32(p));
}

float readBeF32(const uint8_t *p) {
    uint32_t u = readBeU32(p);
    float f = 0;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

double round4(double v) {
    return std::round(v * 10000.0) / 10000.0;
}

std::string avatarJson(std::string_view raw) {
    if (raw.size() < 5) return {};
    const auto *b = reinterpret_cast<const uint8_t *>(raw.data());
    size_t pos = 4;
    uint8_t partsCount = b[pos++];

    nlohmann::json parts = nlohmann::json::array();
    for (uint8_t i = 0; i < partsCount; ++i) {
        if (pos >= raw.size()) return {};
        uint8_t present = b[pos++];
        if (!present) continue;
        if (pos + 36 > raw.size()) return {};
        float sc = readBeF32(b + pos + 28);
        uint32_t cubesSize = readBeU32(b + pos + 32);
        pos += 36;
        if (pos + cubesSize > raw.size()) return {};
        if (cubesSize >= 4 && readBeI32(b + pos) > 0) {
            std::string bone = (i < 8) ? std::string(BoneNames[i]) : ("Part" + std::to_string(i));
            std::string cubesB64 = Util::base64Encode(raw.substr(pos, cubesSize));
            parts.push_back({
                {"bone", bone},
                {"scale", round4(std::isfinite(sc) ? sc : 0.125)},
                {"cubes", cubesB64},
            });
        }
        pos += cubesSize;
    }

    nlohmann::json accessories = nlohmann::json::array();
    if (pos < raw.size()) {
        uint8_t accCount = b[pos++];
        for (uint8_t i = 0; i < accCount; ++i) {
            if (pos + 15 > raw.size()) return {};
            uint8_t slot = b[pos];
            int32_t itemId = readBeI32(b + pos + 1);
            float offset = readBeF32(b + pos + 5);
            float scale = readBeF32(b + pos + 9);
            uint16_t extra = readBeU16(b + pos + 13);
            pos += 15;
            if (pos + extra > raw.size()) return {};
            pos += extra;
            accessories.push_back({
                {"item", itemId},
                {"slot", static_cast<int>(slot)},
                {"offset", round4(std::isfinite(offset) ? offset : 0.0)},
                {"scale", round4(std::isfinite(scale) ? scale : 1.0)},
            });
        }
    }

    nlohmann::json root = {
        {"parts", parts},
        {"accessories", accessories},
    };
    return root.dump(2);
}

} // namespace

ContentImporter::ContentImporter(std::string clientVersion)
    : m_clientVersion(std::move(clientVersion)) {}

void ContentImporter::start(const ImportRequest &request) {
    m_request = request;
    m_urlIndex = 0;
    m_cancelled = false;
    m_finished = false;
    m_lastError.clear();
    if (m_request.urls.empty()) {
        finish(false, I18n::tr("ContentImporter", "No download links available."), 0);
        return;
    }
    tryNext();
}

void ContentImporter::cancel() {
    m_cancelled = true;
    if (m_handle) m_handle->cancel();
    finish(false, I18n::tr("ContentImporter", "Cancelled."), 0);
}

void ContentImporter::tryNext() {
    if (m_cancelled || m_finished) return;
    if (m_urlIndex >= m_request.urls.size()) {
        finish(false,
               m_lastError.empty() ? I18n::tr("ContentImporter", "Download failed.") : m_lastError,
               0);
        return;
    }
    fetch(m_request.urls[m_urlIndex++]);
}

void ContentImporter::fetch(const std::string &url) {
    HttpRequest req;
    req.method = "GET";
    req.url = url;
    req.followRedirects = true;
    req.maxRedirects = 10;
    req.timeoutMs = RequestTimeoutMs;
    req.userAgent = "OpenKogama Launcher";
    req.headers["Accept-Encoding"] = "identity";
    if (m_request.offset >= 0 && m_request.length > 0) {
        req.rangeStart = m_request.offset;
        req.rangeEnd = m_request.offset + m_request.length - 1;
        req.maxResponseBytes = m_request.offset + m_request.length;
    } else {
        req.maxResponseBytes = MaxMapDownload;
    }

    auto weak = weak_from_this();
    m_handle = Http::async(
        std::move(req),
        [weak](HttpResponse res) {
            if (auto self = weak.lock()) self->handleDownloaded(std::move(res));
        },
        [weak](int64_t done, int64_t total) {
            if (auto self = weak.lock()) {
                if (!self->m_cancelled && !self->m_finished && self->onProgress) {
                    self->onProgress(done, total);
                }
            }
        });
}

void ContentImporter::handleDownloaded(HttpResponse res) {
    m_handle.reset();
    if (m_cancelled || m_finished) return;
    if (!res.ok()) {
        m_lastError = res.error.empty() ? ("HTTP " + std::to_string(res.status)) : res.error;
        tryNext();
        return;
    }
    if (!res.effectiveUrl.empty() && !Links::fromArchive(res.effectiveUrl)) {
        m_lastError = I18n::tr("ContentImporter", "Redirected outside archive hosts.");
        tryNext();
        return;
    }

    std::string data = std::move(res.body);
    if (m_request.offset >= 0 && m_request.length > 0) {
        if (static_cast<int64_t>(data.size()) > m_request.length &&
            static_cast<int64_t>(data.size()) >= m_request.offset + m_request.length) {
            data = data.substr(static_cast<size_t>(m_request.offset), static_cast<size_t>(m_request.length));
        }
        if (static_cast<int64_t>(data.size()) != m_request.length) {
            m_lastError = I18n::tr("ContentImporter", "Unexpected download size.");
            tryNext();
            return;
        }
    }
    if (data.empty()) {
        m_lastError = I18n::tr("ContentImporter", "Downloaded file is empty.");
        tryNext();
        return;
    }

    if (m_request.kind != "map") {
        bool ok = false;
        data = Util::zlibDecompressIfZlib(data, &ok);
        if (!ok || data.empty() || data.size() > MaxUnpacked) {
            m_lastError = I18n::tr("ContentImporter", "Could not unpack downloaded data.");
            tryNext();
            return;
        }
    }

    if (!m_request.sha256.empty()) {
        if (Util::toLower(Util::sha256Hex(data)) != Util::toLower(m_request.sha256)) {
            m_lastError = I18n::tr("ContentImporter", "Checksum mismatch.");
            tryNext();
            return;
        }
    }

    if (m_request.kind == "avatar") {
        std::string converted = avatarJson(data);
        if (converted.empty()) {
            m_lastError = I18n::tr("ContentImporter", "Invalid avatar data.");
            tryNext();
            return;
        }
        data = std::move(converted);
    }

    upload(data, m_request.kind != "map" && m_request.kind != "avatar" && m_request.scale.empty());
}

void ContentImporter::upload(const std::string &payload, bool allowScaleRetry) {
    HttpRequest req;
    req.method = "POST";
    req.timeoutMs = RequestTimeoutMs;
    req.followRedirects = false;
    req.body = payload;

    if (m_request.kind == "map") {
        req.url = LocalServerUrl + "/api/worlds/import?name=" + Util::urlEncode(m_request.name);
        if (!m_clientVersion.empty()) req.url += "&client=" + Util::urlEncode(m_clientVersion);
        req.contentType = "application/octet-stream";
    } else if (m_request.kind == "avatar") {
        req.url = LocalServerUrl + "/api/avatars/import";
        req.contentType = "application/json";
    } else {
        req.url = LocalServerUrl + "/api/inventory/import?name=" + Util::urlEncode(m_request.name);
        if (!m_request.scale.empty()) req.url += "&scale=" + Util::urlEncode(m_request.scale);
        req.contentType = "application/octet-stream";
    }

    auto weak = weak_from_this();
    std::string payloadCopy = allowScaleRetry ? payload : std::string{};
    m_handle = Http::async(std::move(req), [weak, allowScaleRetry, payloadCopy = std::move(payloadCopy)](HttpResponse res) {
        auto self = weak.lock();
        if (!self || self->m_cancelled || self->m_finished) return;
        self->m_handle.reset();

        auto j = nlohmann::json::parse(res.body, nullptr, false);
        if (allowScaleRetry && j.is_object() && JsonUtil::get(j, "needsScale", false)) {
            self->m_request.scale = "0.25";
            self->upload(payloadCopy, false);
            return;
        }

        int id = (j.is_object() && j.contains("id") && j["id"].is_number_integer()) ? j["id"].get<int>() : 0;
        if (!res.ok() || id <= 0) {
            std::string err = (j.is_object() && j.contains("error") && j["error"].is_string())
                                  ? j["error"].get<std::string>()
                                  : I18n::tr("ContentImporter", "Could not import into local server.");
            self->finish(false, err, 0);
            return;
        }
        if (self->onProgress) self->onProgress(1, 1);
        self->finish(true, {}, id);
    });
}

void ContentImporter::finish(bool ok, const std::string &error, int id) {
    if (m_finished) return;
    m_finished = true;
    auto cb = onFinished;
    if (cb) cb(ok, error, id);
}
