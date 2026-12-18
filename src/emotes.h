#pragma once

#include <QPixmap>
#include <QString>
#include <QStringList>

class QTextCursor;
class QUrl;

namespace Emotes {

constexpr int Small = 16;
constexpr int Big = 32;

const QStringList &names();
QPixmap picture(const QString &name, int size, qreal ratio);
QPixmap resource(const QUrl &url, qreal ratio);
QString toHtml(const QString &escaped);
QString textOf(const QTextCursor &selected);

}
