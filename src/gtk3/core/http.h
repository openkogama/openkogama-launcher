#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::string body;
    std::string contentType;
    std::map<std::string, std::string> headers;
    int timeoutMs = 10000;
    bool followRedirects = false;
    int maxRedirects = 5;
    int64_t maxResponseBytes = 0; // 0 = unlimited
    int64_t rangeStart = -1;
    int64_t rangeEnd = -1;
    std::string userAgent = "OpenKogama Launcher";
};

struct HttpResponse {
    int status = 0; // 0 on network/timeout/abort/limit error
    std::string body;
    std::string effectiveUrl;
    std::string error;
    bool cancelled = false;

    bool ok() const { return !cancelled && status >= 200 && status < 300; }
};

class HttpHandle {
public:
    void cancel() { m_cancelled.store(true, std::memory_order_relaxed); }
    bool isCancelled() const { return m_cancelled.load(std::memory_order_relaxed); }

private:
    std::atomic<bool> m_cancelled{false};
};

namespace Http {

void init();
void cleanup();

// Synchronous HTTP call (blocks current thread).
HttpResponse sync(const HttpRequest &req, const std::shared_ptr<HttpHandle> &handle = nullptr);

// Synchronous HTTP call while pumping GTK main loop events so UI stays responsive.
HttpResponse syncUi(const HttpRequest &req, const std::shared_ptr<HttpHandle> &handle = nullptr);

// Asynchronous HTTP call: runs in background thread, delivers progress & result on GTK main loop.
std::shared_ptr<HttpHandle> async(
    HttpRequest req,
    std::function<void(HttpResponse)> onDone,
    std::function<void(int64_t done, int64_t total)> onProgress = nullptr);

struct FileDownloadResult {
    int status = 0;
    std::string effectiveUrl;
    std::string error;
    std::string sha256Hex;
    std::string sha512Hex;
    int64_t bytesWritten = 0;
    bool cancelled = false;
    bool ok() const { return !cancelled && status >= 200 && status < 300 && error.empty(); }
};

// Stream download directly to a file with optional SHA-256 and/or SHA-512 hashing.
std::shared_ptr<HttpHandle> downloadToFile(
    HttpRequest req,
    const std::string &destPath,
    bool computeSha256,
    bool computeSha512,
    std::function<void(int64_t done, int64_t total)> onProgress,
    std::function<void(FileDownloadResult)> onDone);

} // namespace Http
