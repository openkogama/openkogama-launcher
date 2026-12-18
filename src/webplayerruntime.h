#ifndef WEBPLAYERRUNTIME_H
#define WEBPLAYERRUNTIME_H

#include <QString>

class QWidget;

namespace WebPlayerRuntime {

bool isWebPlayerFile(const QString &name);
bool ensureInstalled(QWidget *parent, const QString &file);
bool ensurePolicyPort(QWidget *parent);

}

#endif // WEBPLAYERRUNTIME_H
