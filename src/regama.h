#pragma once

#include <QJsonObject>
#include <QString>

namespace Regama {
QString title(const QString &release);
QString titleOf(const QJsonObject &instance);
bool guardsFiles(const QJsonObject &instance);
}
