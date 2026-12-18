#pragma once

#include "core/process.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

class Tunnel : public std::enable_shared_from_this<Tunnel> {
public:
    static constexpr int SecretLength = 32;
    static constexpr int CodeLength = 6;

    static std::shared_ptr<Tunnel> host(const std::string &secret, const std::string &info, bool listed);
    static std::shared_ptr<Tunnel> join(const std::string &code);
    static std::shared_ptr<Tunnel> find(const std::string &code);

    static std::string newSecret();
    static std::string normalize(const std::string &text);
    static bool isAddress(const std::string &address);
    static std::string address(const std::string &code);
    static std::string code(const std::string &address);
    static std::string display(const std::string &code);
    static std::vector<std::string> clients(const nlohmann::json &info);

    std::function<void(const std::string &word, const std::string &rest)> onSaid;
    std::function<void()> onEnded;

    void startAsync();
    void stop();
    bool isRunning() const;

private:
    explicit Tunnel(std::vector<std::string> modeArgs);
    void startNow();
    void finish();

    std::vector<std::string> m_modeArgs;
    std::shared_ptr<ChildProcess> m_process;
    std::string m_buffer;
    bool m_ended = false;
    bool m_stopped = false;
};
