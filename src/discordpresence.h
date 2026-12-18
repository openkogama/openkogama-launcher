#pragma once

#include <QString>
#include <functional>

class QProcess;

namespace DiscordPresence {
struct Playing
{
    QString kind;
    QString title;
    QString address;
};

void show(QProcess *client, const QString &details, const QString &state, const QString &kind);
void join(QProcess *client, const QString &address, const QString &title);
void refresh();
Playing playing();
void onChange(std::function<void()> changed);
}
