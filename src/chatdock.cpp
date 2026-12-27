#include "chatdock.h"
#include "friendspanel.h"
#include "links.h"
#include "personrow.h"
#include "settings.h"
#include "social.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QTextDocument>
#include <QWidget>
#include <algorithm>
#include <functional>
#include <utility>

namespace {

constexpr int Gap = 10;
constexpr int PagesMin = 470;
constexpr int BubbleSize = 40;
constexpr int BubbleEdge = 6;

}

class ChatBubble : public QWidget
{
public:
    ChatBubble(const QString &name, std::function<void()> open, QWidget *parent)
        : QWidget(parent)
        , m_open(std::move(open))
    {
        setFixedSize(BubbleSize + BubbleEdge, BubbleSize + BubbleEdge);
        setToolTip(Qt::convertFromPlainText(name));
        setAccessibleName(name);
    }

    void set(const QList<QPixmap> &faces, int unread)
    {
        m_faces = faces;
        m_unread = unread;
        update();
    }

    int unread() const { return m_unread; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        paintAvatar(painter, QRect(0, BubbleEdge, BubbleSize, BubbleSize), m_faces);
        paintBadge(painter, QPoint(width(), BubbleEdge + 2), m_unread > 99 ? QStringLiteral("99+") : QString::number(m_unread));
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) m_open();
    }

private:
    QList<QPixmap> m_faces;
    std::function<void()> m_open;
    int m_unread = 0;
};

ChatDock::ChatDock(Social *social, FriendsPanel *friends, PlaceOf placeOf, QWidget *area)
    : QObject(area)
    , m_social(social)
    , m_friends(friends)
    , m_placeOf(std::move(placeOf))
    , m_area(area)
{
    connect(m_social, &Social::changed, this, &ChatDock::refresh);
    connect(m_social, &Social::wrote, this, &ChatDock::wrote);
}

int ChatDock::unreadIn(qint64 chat) const
{
    if (const Friend *person = m_social->friendIn(chat)) return person->unread;
    if (const Crew *crew = m_social->crewIn(chat)) return crew->unread;
    return 0;
}

bool ChatDock::muted(qint64 chat) const
{
    const Friend *person = m_social->friendIn(chat);
    return Settings::socialMuted(person ? QStringLiteral("friend-%1").arg(person->id) : QStringLiteral("crew-%1").arg(chat));
}

ChatDock::Item *ChatDock::find(qint64 chat)
{
    for (Item &item : m_items)
        if (item.chat == chat) return &item;
    return nullptr;
}

void ChatDock::add(qint64 chat)
{
    auto *window = new ChatWindow(chat, m_social, m_friends, m_placeOf, m_area);
    window->hide();
    connect(window, &ChatWindow::closed, this, [this, chat]() { hide(chat); });
    connect(window, &ChatWindow::joinRequested, this, &ChatDock::joinRequested, Qt::QueuedConnection);
    connect(window, &ChatWindow::importRequested, this, &ChatDock::importRequested, Qt::QueuedConnection);
    auto *bubble = new ChatBubble(window->title(), [this, chat]() { open(chat); }, m_area);
    bubble->set(window->faces(), unreadIn(chat));
    bubble->hide();
    m_items.append({chat, window, bubble, false});
}

void ChatDock::open(qint64 chat)
{
    if (!m_social->friendIn(chat) && !m_social->crewIn(chat)) {
        m_wanted = chat;
        return;
    }
    if (!find(chat)) add(chat);
    Item *item = find(chat);
    item->open = true;
    m_items.move(item - m_items.data(), 0);
    place();
    m_items.first().window->write();
}

void ChatDock::hide(qint64 chat)
{
    if (Item *item = find(chat)) item->open = false;
    place();
}

void ChatDock::remove(qint64 chat)
{
    for (qsizetype i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).chat != chat) continue;
        m_items.at(i).window->hide();
        m_items.at(i).window->deleteLater();
        m_items.at(i).bubble->hide();
        m_items.at(i).bubble->deleteLater();
        m_items.removeAt(i);
        break;
    }
    place();
}

void ChatDock::refresh()
{
    QList<qint64> gone;
    for (const Item &item : std::as_const(m_items)) {
        if (!m_social->friendIn(item.chat) && !m_social->crewIn(item.chat)) gone.append(item.chat);
        else {
            item.window->refresh();
            item.bubble->set(item.window->faces(), unreadIn(item.chat));
        }
    }
    for (const qint64 chat : std::as_const(gone)) remove(chat);
    place();
    if (m_wanted && (m_social->friendIn(m_wanted) || m_social->crewIn(m_wanted))) open(std::exchange(m_wanted, 0));
}

void ChatDock::redraw()
{
    for (const Item &item : std::as_const(m_items)) item.window->redraw();
}

void ChatDock::wrote(qint64 chat)
{
    if (muted(chat)) return;
    if (!find(chat)) add(chat);
    Item *item = find(chat);
    if (item->open && item->window->watched()) return;
    if (item->open) item->window->blink(true);
    place();
    QApplication::alert(m_area->window());
    if (!m_area->window()->isActiveWindow()) emit unreadMessage(chat, item->window->title());
}

void ChatDock::setArea(const QRect &area, const QPoint &corner)
{
    if (area == m_rect && corner == m_corner) return;
    m_rect = area;
    m_corner = corner;
    place();
}

void ChatDock::place()
{
    const int room = std::max(1, (m_rect.width() - PagesMin) / (ChatWindow::Width + Gap));
    int opened = 0;
    for (Item &item : m_items)
        if (item.open && ++opened > room) item.open = false;

    QList<qint64> open;
    int right = m_rect.right() + 1;
    int tallest = 0;
    for (const Item &item : std::as_const(m_items)) {
        if (item.open) {
            item.window->setLimit(m_rect.height());
            item.window->move(right - ChatWindow::Width, m_rect.bottom() + 1 - item.window->height());
            item.window->raise();
            tallest = std::max(tallest, item.window->height());
            right -= ChatWindow::Width + Gap;
            open.append(item.chat);
        }
        item.window->setVisible(item.open);
    }
    m_friends->setOpenChats(open);

    int left = m_corner.x() - (open.isEmpty() ? 0 : m_rect.right() + 1 - right);
    for (const Item &item : std::as_const(m_items)) {
        const bool shown = !m_corner.isNull() && !item.open && item.bubble->unread() > 0;
        item.bubble->setVisible(shown);
        if (!shown) continue;
        left -= item.bubble->width() + Gap;
        item.bubble->move(left, m_corner.y() - item.bubble->height() - Gap);
        item.bubble->raise();
    }

    const QSize taken(m_rect.right() + 1 - right, tallest);
    if (taken == m_openSize) return;
    m_openSize = taken;
    emit rearranged();
}
