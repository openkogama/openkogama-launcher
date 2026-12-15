#pragma once

#include "links.h"
#include "core/http.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class ContentImporter : public std::enable_shared_from_this<ContentImporter> {
public:
    explicit ContentImporter(std::string clientVersion);

    std::function<void(int64_t done, int64_t total)> onProgress;
    std::function<void(bool ok, const std::string &error, int id)> onFinished;

    void start(const ImportRequest &request);
    void cancel();

private:
    void tryNext();
    void fetch(const std::string &url);
    void handleDownloaded(HttpResponse res);
    void upload(const std::string &payload, bool allowScaleRetry);
    void finish(bool ok, const std::string &error, int id);

    std::string m_clientVersion;
    ImportRequest m_request;
    size_t m_urlIndex = 0;
    std::shared_ptr<HttpHandle> m_handle;
    std::string m_lastError;
    bool m_cancelled = false;
    bool m_finished = false;
};
