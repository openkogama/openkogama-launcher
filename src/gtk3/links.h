#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

struct ImportRequest {
    std::string kind; // "map" | "model" | "avatar"
    std::string name;
    std::vector<std::string> urls;
    int64_t offset = -1;
    int64_t length = -1;
    std::string sha256;
    std::string scale;
    std::string published;
};

namespace Links {

std::string find(int argc, char *argv[]);
std::string serverOf(const std::string &link);
std::string signInCodeOf(const std::string &link);
bool fromArchive(const std::string &urlStr);
std::optional<ImportRequest> importOf(const std::string &link);

bool forward(const std::string &link);
void listen(std::function<void(const std::string &)> onOpen);
void stopListening();
void registerScheme();
void registerSchemeFor(const std::string &execPath);
std::string takeStartupToken();

} // namespace Links
