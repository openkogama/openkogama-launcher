#pragma once

#include "core/process.h"

#include <gtk/gtk.h>

#include <string>
#include <vector>

namespace GameRuntime {

struct ProtonBuild {
    std::string name;
    std::string path;
};

bool needsWine(const std::string &program);
bool wineAvailable();
bool systemWineFound();
bool ensureAvailable(GtkWindow *parent);
bool installProton(GtkWindow *parent, std::string *installedPath = nullptr);
std::vector<ProtonBuild> installedProtons();
std::string activeProton();
std::string gameHome();
std::string gameTemp();
std::string windowsPath(const std::string &path);
std::string serverExecutable();
std::string serverProgram();
bool hasServer();
bool isServerProgram(const std::string &program);
void prepare(ChildProcess *process);
std::string registryValue(const std::string &key, const std::string &name);
bool setRegistryValue(const std::string &key, const std::string &name, const std::string &value);

} // namespace GameRuntime
