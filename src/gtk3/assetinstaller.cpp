#include "assetinstaller.h"
#include "gameruntime.h"
#include "paths.h"
#include "core/util.h"
#include "core/jsonutil.h"

#include <nlohmann/json.hpp>

#include <cstdlib>

std::string AssetInstaller::versionOf(const std::string &instancePath) {
    bool ok = false;
    std::string raw = Util::readFile(instancePath + "/instance.json", &ok);
    if (!ok) return {};
    auto j = nlohmann::json::parse(raw, nullptr, false);
    if (!j.is_object()) return {};
    std::string version = JsonUtil::get(j, "version", "");
    std::string unity = JsonUtil::get(j, "unityVersion", "");
    if (version.empty() || unity.empty()) return version;
    return version + "@" + unity;
}

void AssetInstaller::flushLines() {
    size_t pos = 0;
    while ((pos = m_buffer.find('\n')) != std::string::npos) {
        std::string line = Util::trim(m_buffer.substr(0, pos));
        m_buffer.erase(0, pos + 1);
        auto parts = Util::splitWhitespace(line);
        if (parts.size() == 3 && parts[0] == "progress" && onProgress) {
            int64_t done = std::strtoll(parts[1].c_str(), nullptr, 10);
            int64_t total = std::strtoll(parts[2].c_str(), nullptr, 10);
            onProgress(done, total);
        }
    }
}

void AssetInstaller::start(const std::string &version) {
    m_cancelled = false;
    m_buffer.clear();
    if (version.empty() || !GameRuntime::hasServer()) {
        auto cb = onFinished;
        if (cb) Util::postToMain([cb]() { cb(false); });
        return;
    }

    Util::ensureDir(Paths::serverData());
    m_process = std::make_shared<ChildProcess>();
    m_process->setProgram(GameRuntime::serverProgram());
    m_process->setArguments({"install", version});
    m_process->setWorkingDirectory(Paths::serverData());
    m_process->setMergeChannels(true);
    GameRuntime::prepare(m_process.get());

    auto weak = weak_from_this();
    m_process->onStdout = [weak](const std::string &chunk) {
        auto self = weak.lock();
        if (!self || self->m_cancelled) return;
        self->m_buffer.append(chunk);
        self->flushLines();
    };
    m_process->onFinished = [weak](int exitCode, bool crashed) {
        auto self = weak.lock();
        if (!self || self->m_cancelled) return;
        if (!self->m_buffer.empty()) {
            self->m_buffer.push_back('\n');
            self->flushLines();
        }
        self->m_process.reset();
        auto cb = self->onFinished;
        if (cb) cb(!crashed && exitCode == 0);
    };

    if (!m_process->start()) {
        m_process.reset();
        auto cb = onFinished;
        if (cb) Util::postToMain([cb]() { cb(false); });
    }
}

void AssetInstaller::cancel() {
    m_cancelled = true;
    onProgress = nullptr;
    onFinished = nullptr;
    if (m_process) {
        m_process->onStdout = nullptr;
        m_process->onFinished = nullptr;
        m_process->kill();
        m_process.reset();
    }
}
