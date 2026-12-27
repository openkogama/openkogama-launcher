#pragma once

#include "chatwindow.h"

#include <QList>
#include <QObject>
#include <QPoint>
#include <QRect>
#include <functional>

class ChatBubble;
class FriendsPanel;
class Social;

class ChatDock : public QObject
{
    Q_OBJECT

public:
    using PlaceOf = std::function<ChatWindow::Place(const QString &)>;

    ChatDock(Social *social, FriendsPanel *friends, PlaceOf placeOf, QWidget *area);
    void open(qint64 chat);
    void setArea(const QRect &area, const QPoint &corner);
    QSize openSize() const { return m_openSize; }
    void redraw();

signals:
    void rearranged();
    void joinRequested(const QString &address, const QString &title);
    void importRequested(const ImportRequest &request);
    void unreadMessage(qint64 chat, const QString &name);

private:
    struct Item
    {
        qint64 chat;
        ChatWindow *window;
        ChatBubble *bubble;
        bool open;
    };

    Item *find(qint64 chat);
    void add(qint64 chat);
    void hide(qint64 chat);
    void remove(qint64 chat);
    void refresh();
    void wrote(qint64 chat);
    void place();
    int unreadIn(qint64 chat) const;
    bool muted(qint64 chat) const;

    Social *m_social;
    FriendsPanel *m_friends;
    PlaceOf m_placeOf;
    QWidget *m_area;
    QRect m_rect;
    QPoint m_corner;
    QSize m_openSize{0, 0};
    QList<Item> m_items;
    qint64 m_wanted = 0;
};
