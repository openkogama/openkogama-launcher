#pragma once

#include <optional>
#include <string>
#include <vector>

namespace ServerFeatures {

std::optional<std::vector<std::string>> fetch(const std::string &serverUrl, int timeoutMs = 3000);
std::vector<std::string> rules(const std::string &serverUrl, int timeoutMs = 3000);
bool starting(const std::string &serverUrl, int timeoutMs = 3000);
std::string address(const std::string &serverUrl);
int udpPort(const std::string &serverUrl);
bool allows(const std::optional<std::vector<std::string>> &features, const std::string &feature);

} // namespace ServerFeatures
