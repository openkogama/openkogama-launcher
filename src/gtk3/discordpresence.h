#pragma once

#include "core/process.h"

#include <memory>
#include <string>

namespace DiscordPresence {

void show(const std::shared_ptr<ChildProcess> &client, const std::string &details, const std::string &state);
void join(const std::shared_ptr<ChildProcess> &client, const std::string &address, const std::string &title = {});
void refresh();

} // namespace DiscordPresence
