#include "chatdock.h"
#include "personrow.h"
#include "settings.h"
#include "social.h"

#include <QApplication>
#include <QFrame>
#include <QMouseEvent>
#include <QPainter>
#include <QWidget>
#include <algorithm>
#include <functional>
#include <utility>

namespace {

constexpr int Gap = 10;
constexpr int PagesMin = 470;
constexpr int PillWidth = 38;
constexpr int PillHeight = 42;
constexpr int PillShade = 5;
constexpr int BadgeHeight = 14;
const QColor PillColor(0x0b, 0x0c, 0x0f);
const QColor BadgeColor(0xff, 0x8a, 0x00);

}

class ChatBubble : public QWidget
{
public:
    ChatBubble(const QString &name, std::function<void()> open, std::function<void()> close, QWidget *parent)
        : QWidget(parent)
        , m_name(name)
        , m_open(std::move(open))
        , m_close(std::move(close))
    {
        setFixedSize(PillWidth + 2 * PillShade, PillHeight + PillShade);
        setToolTip(name);
        setAccessibleName(name);
    }

    void setFace(const QPixmap &face)
    {
        m_face = face;
        update();
    }

    void setUnread(int unread)
    {
        if (unread == m_unread) return;
        m_unread = unread;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF pill(PillShade, PillShade, PillWidth, PillHeight * 2);
        painter.setPen(Qt::NoPen);
        painter.setBrush(PillColor);
        painter.drawRoundedRect(pill, PillWidth / 2.0, PillWidth / 2.0);
        const QRect picture(PillShade + 2, PillShade + 2, PillWidth - 4, PillWidth - 4);
        paintAvatar(painter, picture, m_name, m_face);
        if (m_unread == 0) return;
        QFont bold = font();
        bold.setBold(true);
        bold.setPixelSize(10);
        painter.setFont(bold);
        const QString count = m_unread > 99 ? QStringLiteral("99+") : QString::number(m_unread);
        const int badgeWidth = std::max(BadgeHeight, painter.fontMetrics().horizontalAdvance(count) + 8);
        const QRect badge(width() - badgeWidth, 2, badgeWidth, BadgeHeight);
        painter.setPen(Qt::NoPen);
        painter.setBrush(BadgeColor);
        painter.drawRoundedRect(badge, BadgeHeight / 2.0, BadgeHeight / 2.0);
        painter.setPen(Qt::white);
        painter.drawText(badge, Qt::AlignCenter, count);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (!rect().contains(event->position().toPoint())) return;
        const std::function<void()> act = event->button() == Qt::LeftButton ? m_open : event->button() == Qt::MiddleButton ? m_close : nullptr;
        if (act) act();
    }

private:
    QString m_name;
    QPixmap m_face;
    std::function<void()> m_open;
    std::function<void()> m_close;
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
    connect(window, &ChatWindow::resized, this, &ChatDock::place);
    connect(window, &ChatWindow::closed, this, [this, chat]() { close(chat); });
    connect(window, &ChatWindow::minimized, this, [this, chat]() { minimize(chat); });
    connect(window, &ChatWindow::joinRequested, this, &ChatDock::joinRequested);
    connect(window, &ChatWindow::importRequested, this, &ChatDock::importRequested);
    auto *bubble = new ChatBubble(window->title(), [this, chat]() { open(chat); }, [this, chat]() { close(chat); }, m_area);
    bubble->setUnread(unreadIn(chat));
    bubble->setFace(window->face());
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

void ChatDock::minimize(qint64 chat)
{
    if (Item *item = find(chat)) item->open = false;
    place();
}

void ChatDock::close(qint64 chat)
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
            item.bubble->setUnread(unreadIn(item.chat));
            item.bubble->setFace(item.window->face());
        }
    }
    for (const qint64 chat : std::as_const(gone)) close(chat);
    if (m_wanted && (m_social->friendIn(m_wanted) || m_social->crewIn(m_wanted))) open(std::exchange(m_wanted, 0));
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

void ChatDock::setArea(const QRect &area, const QRect &column)
{
    if (area == m_rect && column == m_column) return;
    m_rect = area;
    m_column = column;
    place();
}

void ChatDock::place()
{
    const int room = std::max(1, (m_rect.width() - PagesMin) / (ChatWindow::Width + Gap));
    int opened = 0;
    for (Item &item : m_items)
        if (item.open && ++opened > room) item.open = false;

    int right = m_column.right() + 1;
    int bottom = m_column.bottom() + 1;
    int top = m_column.bottom() + 1;
    for (const Item &item : std::as_const(m_items)) {
        item.bubble->setVisible(!item.open);
        if (item.open) continue;
        if (right - item.bubble->width() < m_column.left()) {
            right = m_column.right() + 1;
            bottom -= item.bubble->height();
        }
        item.bubble->move(right - item.bubble->width(), bottom - item.bubble->height());
        item.bubble->raise();
        top = item.bubble->y();
        right -= item.bubble->width() - PillShade;
    }

    right = m_rect.right() + 1;
    int tallest = 0;
    for (const Item &item : std::as_const(m_items)) {
        if (item.open) {
            item.window->setLimit(m_rect.height());
            item.window->move(right - ChatWindow::Width, m_rect.bottom() + 1 - item.window->height());
            item.window->raise();
            tallest = std::max(tallest, item.window->height());
            right -= ChatWindow::Width + Gap;
        }
        item.window->setVisible(item.open);
    }

    const int used = m_column.bottom() + 1 - top;
    const QSize taken(m_rect.right() + 1 - right, tallest);
    if (used == m_bubbleHeight && taken == m_openSize) return;
    m_bubbleHeight = used;
    m_openSize = taken;
    emit rearranged();
}
