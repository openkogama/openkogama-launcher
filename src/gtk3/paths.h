#pragma once

#include <string>

inline std::string LocalServerUrl = "http://127.0.0.1:8080";
inline int LocalHttpPort = 8080;
inline int LocalPhotonPort = 5055;

namespace Paths {

// Allows unit tests to isolate data directory cleanly.
void setDataOverride(const std::string &dir);

std::string data();
std::string instances();
std::string mods();
std::string player();
std::string server();
std::string serverData();

} // namespace Paths
