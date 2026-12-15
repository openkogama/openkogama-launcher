#pragma once

#include <string>

namespace SingleInstance {

int release(const std::string &instances);
int running(const std::string &instance);

} // namespace SingleInstance
