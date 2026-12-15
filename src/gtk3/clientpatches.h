#pragma once

#include <optional>
#include <string>
#include <vector>

struct ClientPatch {
    std::string id;
    std::string name;
    std::string description;
};

namespace ClientPatches {

std::vector<ClientPatch> all();

std::vector<std::string> apply(const std::string &instancePath,
                               const std::string &serverUrl,
                               const std::string &clientVersion,
                               const std::optional<std::vector<std::string>> &features,
                               std::vector<std::string> *active = nullptr,
                               std::string *themes = nullptr,
                               bool tunneled = false);

std::vector<std::string> applyWeb(const std::string &file);

} // namespace ClientPatches
