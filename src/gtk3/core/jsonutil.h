#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>

namespace JsonUtil {

inline std::string get(const nlohmann::json &j, const char *key, const char *fallback) {
    if (!j.is_object()) return fallback ? std::string(fallback) : std::string{};
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return fallback ? std::string(fallback) : std::string{};
    return it->get<std::string>();
}

inline std::string get(const nlohmann::json &j, const char *key, const std::string &fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return fallback;
    return it->get<std::string>();
}

inline std::string get(const nlohmann::json &j, const std::string &key, const char *fallback) {
    return get(j, key.c_str(), fallback);
}

inline std::string get(const nlohmann::json &j, const std::string &key, const std::string &fallback) {
    return get(j, key.c_str(), fallback);
}

inline bool get(const nlohmann::json &j, const char *key, bool fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

inline int get(const nlohmann::json &j, const char *key, int fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    return it->get<int>();
}

inline int get(const nlohmann::json &j, const std::string &key, int fallback) {
    return get(j, key.c_str(), fallback);
}

inline int64_t get(const nlohmann::json &j, const char *key, int64_t fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    return it->get<int64_t>();
}

inline float get(const nlohmann::json &j, const char *key, float fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    return it->get<float>();
}

inline double get(const nlohmann::json &j, const char *key, double fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    return it->get<double>();
}

} // namespace JsonUtil
