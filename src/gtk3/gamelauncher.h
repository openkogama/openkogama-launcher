#pragma once

#include "core/process.h"

#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <string>

namespace GameLauncher {

std::shared_ptr<ChildProcess> start(
    const std::string &path,
    const std::string &exe,
    const std::string &url,
    const std::string &mode,
    int world,
    GtkWindow *parent,
    const std::string &code = {},
    const std::function<void()> &retry = {});

bool resumeJoin();

} // namespace GameLauncher
