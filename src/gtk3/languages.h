#pragma once

#include <functional>
#include <string>
#include <vector>

namespace Languages {

std::vector<std::string> available();
std::string nameOf(const std::string &code);
std::string current();
void install();
void reload();

int addChangedListener(std::function<void()> cb);
void removeChangedListener(int id);

} // namespace Languages
