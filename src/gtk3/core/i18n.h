#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace I18n {

// Load translations for a language code (e.g. "tr", "fr", "en", or "" for system locale).
void load(const std::string &langCode);
std::string activeLanguage();

// Translate a message in a Qt Linguist context.
std::string tr(std::string_view context, std::string_view source);

// Translate a plural message (%n replaced with count).
std::string trn(std::string_view context, std::string_view source, int n);

// Format Qt-style %1, %2, ... placeholders safely (single-pass or ordered).
std::string fmt(std::string_view pattern, const std::vector<std::string> &args);

inline std::string fmt(std::string_view pattern, std::string_view a1) {
    return fmt(pattern, std::vector<std::string>{std::string(a1)});
}
inline std::string fmt(std::string_view pattern, std::string_view a1, std::string_view a2) {
    return fmt(pattern, std::vector<std::string>{std::string(a1), std::string(a2)});
}
inline std::string fmt(std::string_view pattern, std::string_view a1, std::string_view a2, std::string_view a3) {
    return fmt(pattern, std::vector<std::string>{std::string(a1), std::string(a2), std::string(a3)});
}

} // namespace I18n
