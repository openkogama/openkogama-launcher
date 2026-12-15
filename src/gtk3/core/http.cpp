#include "core/http.h"
#include "core/util.h"

#include <curl/curl.h>
#include <glib.h>
#include <gtk/gtk.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace {

std::once_flag g_curlInitFlag;

struct MemorySink {
    std::string *out = nullptr;
    int64_t limit = 0;
    bool exceeded = false;
    std::shared_ptr<HttpHandle> handle;
};

size_t writeMemoryCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    auto *sink = static_cast<MemorySink *>(userdata);
    if (sink->handle && sink->handle->isCancelled()) return 0;
    size_t total = size * nmemb;
    if (sink->limit > 0 && static_cast<int64_t>(sink->out->size() + total) > sink->limit) {
        sink->exceeded = true;
        return 0;
    }
    sink->out->append(ptr, total);
    return total;
}

struct HeaderCheck {
    int64_t limit = 0;
    bool exceeded = false;
};

size_t headerCb(char *buffer, size_t size, size_t nitems, void *userdata) {
    auto *hc = static_cast<HeaderCheck *>(userdata);
    size_t total = size * nitems;
    if (hc->limit > 0) {
        std::string_view line(buffer, total);
        if (Util::startsWithI(line, "content-length:")) {
            std::string val = Util::trim(line.substr(15));
            long long cl = std::strtoll(val.c_str(), nullptr, 10);
            if (cl > hc->limit) {
                hc->exceeded = true;
                return 0;
            }
        }
    }
    return total;
}

struct ProgressCtx {
    std::shared_ptr<HttpHandle> handle;
    std::function<void(int64_t, int64_t)> cb;
    int64_t lastEmitMs = 0;
};

int xferInfoCb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
    auto *ctx = static_cast<ProgressCtx *>(clientp);
    if (ctx->handle && ctx->handle->isCancelled()) return 1;
    if (ctx->cb) {
        int64_t now = Util::nowMs();
        if (now - ctx->lastEmitMs >= 50 || (dltotal > 0 && dlnow >= dltotal)) {
            ctx->lastEmitMs = now;
            auto cbCopy = ctx->cb;
            int64_t d = static_cast<int64_t>(dlnow);
            int64_t t = static_cast<int64_t>(dltotal);
            Util::postToMain([cbCopy, d, t]() { cbCopy(d, t); });
        }
    }
    return 0;
}

struct FileSink {
    FILE *fp = nullptr;
    GChecksum *sha256 = nullptr;
    GChecksum *sha512 = nullptr;
    int64_t written = 0;
    std::shared_ptr<HttpHandle> handle;
    bool writeError = false;
};

size_t writeFileCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    auto *sink = static_cast<FileSink *>(userdata);
    if (sink->handle && sink->handle->isCancelled()) return 0;
    size_t total = size * nmemb;
    if (std::fwrite(ptr, 1, total, sink->fp) != total) {
        sink->writeError = true;
        return 0;
    }
    if (sink->sha256) {
        g_checksum_update(sink->sha256, reinterpret_cast<const guchar *>(ptr), static_cast<gssize>(total));
    }
    if (sink->sha512) {
        g_checksum_update(sink->sha512, reinterpret_cast<const guchar *>(ptr), static_cast<gssize>(total));
    }
    sink->written += static_cast<int64_t>(total);
    return total;
}

void configureCommonCurl(CURL *curl, const HttpRequest &req, struct curl_slist **hdrList) {
    curl_easy_setopt(curl, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (req.timeoutMs > 0) {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(req.timeoutMs));
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(std::min(req.timeoutMs, 10000)));
    }
    if (!req.userAgent.empty()) {
        curl_easy_setopt(curl, CURLOPT_USERAGENT, req.userAgent.c_str());
    }
    if (req.followRedirects) {
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, static_cast<long>(req.maxRedirects));
        // Prevent https -> http downgrade on redirects
        if (Util::startsWithI(req.url, "https://")) {
#if LIBCURL_VERSION_NUM >= 0x075500
            curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
            curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
        } else {
#if LIBCURL_VERSION_NUM >= 0x075500
            curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
            curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
        }
    } else {
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    }

    if (req.rangeStart >= 0 && req.rangeEnd >= req.rangeStart) {
        std::string range = std::to_string(req.rangeStart) + "-" + std::to_string(req.rangeEnd);
        curl_easy_setopt(curl, CURLOPT_RANGE, range.c_str());
    }

    if (req.method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(req.body.size()));
    }

    if (!req.contentType.empty()) {
        std::string h = "Content-Type: " + req.contentType;
        *hdrList = curl_slist_append(*hdrList, h.c_str());
    }
    for (const auto &[k, v] : req.headers) {
        std::string h = k + ": " + v;
        *hdrList = curl_slist_append(*hdrList, h.c_str());
    }
    // Disable Expect: 100-continue which slows down small local POSTs
    if (req.method == "POST") {
        *hdrList = curl_slist_append(*hdrList, "Expect:");
    }
    if (*hdrList) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, *hdrList);
    }
}

HttpResponse executeMemory(const HttpRequest &req,
                           const std::shared_ptr<HttpHandle> &handle,
                           std::function<void(int64_t, int64_t)> onProgress) {
    Http::init();
    HttpResponse res;
    if (handle && handle->isCancelled()) {
        res.cancelled = true;
        return res;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        res.error = "curl_easy_init failed";
        return res;
    }

    struct curl_slist *hdrList = nullptr;
    configureCommonCurl(curl, req, &hdrList);

    MemorySink sink{&res.body, req.maxResponseBytes, false, handle};
    HeaderCheck hc{req.maxResponseBytes, false};
    ProgressCtx pctx{handle, std::move(onProgress), 0};

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeMemoryCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, headerCb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hc);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferInfoCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);

    CURLcode rc = curl_easy_perform(curl);

    char *effUrl = nullptr;
    if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effUrl) == CURLE_OK && effUrl) {
        res.effectiveUrl = effUrl;
    }
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);

    if (handle && handle->isCancelled()) {
        res.cancelled = true;
        res.status = 0;
        res.body.clear();
    } else if (sink.exceeded || hc.exceeded) {
        res.status = 0;
        res.body.clear();
        res.error = "Response exceeded size limit";
    } else if (rc != CURLE_OK) {
        res.status = 0;
        res.body.clear();
        res.error = curl_easy_strerror(rc);
    } else {
        res.status = static_cast<int>(code);
    }

    if (hdrList) curl_slist_free_all(hdrList);
    curl_easy_cleanup(curl);
    return res;
}

} // namespace

namespace Http {

void init() {
    std::call_once(g_curlInitFlag, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

void cleanup() {
    // Keep curl initialized for process lifetime to avoid race with detached worker threads
}

HttpResponse sync(const HttpRequest &req, const std::shared_ptr<HttpHandle> &handle) {
    return executeMemory(req, handle, nullptr);
}

HttpResponse syncUi(const HttpRequest &req, const std::shared_ptr<HttpHandle> &handle) {
    auto done = std::make_shared<std::atomic<bool>>(false);
    auto result = std::make_shared<HttpResponse>();
    std::thread([req, handle, done, result]() {
        *result = executeMemory(req, handle, nullptr);
        done->store(true, std::memory_order_release);
        g_main_context_wakeup(nullptr);
    }).detach();

    GMainContext *ctx = g_main_context_default();
    while (!done->load(std::memory_order_acquire)) {
        g_main_context_iteration(ctx, TRUE);
    }
    return *result;
}

std::shared_ptr<HttpHandle> async(
    HttpRequest req,
    std::function<void(HttpResponse)> onDone,
    std::function<void(int64_t done, int64_t total)> onProgress) {
    auto handle = std::make_shared<HttpHandle>();
    std::thread([req = std::move(req), handle, onDone = std::move(onDone),
                 onProgress = std::move(onProgress)]() mutable {
        HttpResponse res = executeMemory(req, handle, std::move(onProgress));
        if (onDone) {
            Util::postToMain([onDone = std::move(onDone), res = std::move(res)]() mutable {
                onDone(std::move(res));
            });
        }
    }).detach();
    return handle;
}

std::shared_ptr<HttpHandle> downloadToFile(
    HttpRequest req,
    const std::string &destPath,
    bool computeSha256,
    bool computeSha512,
    std::function<void(int64_t done, int64_t total)> onProgress,
    std::function<void(FileDownloadResult)> onDone) {
    auto handle = std::make_shared<HttpHandle>();
    std::thread([req = std::move(req), destPath, computeSha256, computeSha512, handle,
                 onProgress = std::move(onProgress), onDone = std::move(onDone)]() mutable {
        Http::init();
        FileDownloadResult res;
        FILE *fp = std::fopen(destPath.c_str(), "wb");
        if (!fp) {
            res.error = "Cannot open file for writing";
            if (onDone) {
                Util::postToMain([onDone = std::move(onDone), res = std::move(res)]() mutable {
                    onDone(std::move(res));
                });
            }
            return;
        }

        CURL *curl = curl_easy_init();
        struct curl_slist *hdrList = nullptr;
        FileSink sink;
        sink.fp = fp;
        sink.handle = handle;
        if (computeSha256) sink.sha256 = g_checksum_new(G_CHECKSUM_SHA256);
        if (computeSha512) sink.sha512 = g_checksum_new(G_CHECKSUM_SHA512);
        ProgressCtx pctx{handle, std::move(onProgress), 0};

        if (curl) {
            configureCommonCurl(curl, req, &hdrList);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFileCb);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferInfoCb);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);

            CURLcode rc = curl_easy_perform(curl);

            char *effUrl = nullptr;
            if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effUrl) == CURLE_OK && effUrl) {
                res.effectiveUrl = effUrl;
            }
            long code = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
            res.status = static_cast<int>(code);
            res.bytesWritten = sink.written;

            if (handle && handle->isCancelled()) {
                res.cancelled = true;
                res.status = 0;
            } else if (sink.writeError) {
                res.error = "Write failed";
                res.status = 0;
            } else if (rc != CURLE_OK) {
                res.error = curl_easy_strerror(rc);
                res.status = 0;
            }

            if (hdrList) curl_slist_free_all(hdrList);
            curl_easy_cleanup(curl);
        } else {
            res.error = "curl_easy_init failed";
        }

        std::fclose(fp);
        if (sink.sha256) {
            res.sha256Hex = g_checksum_get_string(sink.sha256);
            g_checksum_free(sink.sha256);
        }
        if (sink.sha512) {
            res.sha512Hex = g_checksum_get_string(sink.sha512);
            g_checksum_free(sink.sha512);
        }

        if (onDone) {
            Util::postToMain([onDone = std::move(onDone), res = std::move(res)]() mutable {
                onDone(std::move(res));
            });
        }
    }).detach();
    return handle;
}

} // namespace Http
