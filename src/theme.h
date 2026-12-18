#ifndef THEME_H
#define THEME_H

#include <QStringList>

class QAction;
class QApplication;
class QIcon;
class QTabBar;

namespace Theme {

void apply(QApplication &app);
void use(const QString &style, const QString &theme);
bool dark();
QString color(const QString &name);
QIcon icon(const QString &path);
QStringList styles();
QString style();
bool alwaysDark(const QString &style);
void decorate(QTabBar *tabs, const QStringList &icons, bool main);
void decorate(QAction *action, const QString &icon);

}

#endif // THEME_H
