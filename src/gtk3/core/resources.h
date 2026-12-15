#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Resources {

std::optional<std::span<const uint8_t>> get(std::string_view path);
std::string text(std::string_view path);
std::vector<std::string> list(std::string_view prefix);

} // namespace Resources
