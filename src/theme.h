#ifndef THEME_H
#define THEME_H

#include <QStringList>

class QAction;
class QApplication;
class QColor;
class QIcon;
class QPixmap;
class QTabBar;

namespace Theme {

void apply(QApplication &app);
void use(const QString &style, const QString &theme);
bool dark();
QString color(const QString &name);
QIcon icon(const QString &path);
QIcon toolIcon(const QString &name, int size);
QPixmap glyph(const QString &name, const QColor &color, int size, qreal ratio);
QColor shade(int alpha);
int corner();
QStringList styles();
QString style();
bool alwaysDark(const QString &style);
void decorate(QTabBar *tabs, const QStringList &icons, bool main);
void decorate(QAction *action, const QString &icon);

}

#endif // THEME_H
