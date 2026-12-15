#pragma once

#include <optional>
#include <string>
#include <vector>

namespace PlayerProfile {

std::string send(const std::string &url, const std::string &key, bool everything,
                 const std::optional<std::vector<std::string>> &features);
void keep(const std::string &url, const std::string &key, bool local);
void refresh();

} // namespace PlayerProfile
