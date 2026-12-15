#pragma once

#include "core/process.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class AssetInstaller : public std::enable_shared_from_this<AssetInstaller> {
public:
    AssetInstaller() = default;

    std::function<void(int64_t done, int64_t total)> onProgress;
    std::function<void(bool ok)> onFinished;

    void start(const std::string &version);
    void cancel();

    static std::string versionOf(const std::string &instancePath);

private:
    void flushLines();

    std::shared_ptr<ChildProcess> m_process;
    std::string m_buffer;
    bool m_cancelled = false;
};
