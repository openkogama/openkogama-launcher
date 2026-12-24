#include "regama.h"

namespace {
constexpr int GuardedEngine = 6000;
}

QString Regama::title(const QString &release)
{
    return release.isEmpty() ? QString() : "Regama " + release;
}

QString Regama::titleOf(const QJsonObject &instance)
{
    return title(instance.value("regama").toString().trimmed());
}

bool Regama::guardsFiles(const QJsonObject &instance)
{
    return !titleOf(instance).isEmpty() && instance.value("unityVersion").toString().section('.', 0, 0).toInt() >= GuardedEngine;
}
