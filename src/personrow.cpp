#include "personrow.h"

#include <QMouseEvent>
#include <QPainter>

namespace {

constexpr int AvatarSize = 40;
constexpr int AvatarLeft = 8;
constexpr int AvatarTop = 7;
constexpr int TextLeft = AvatarLeft + AvatarSize + 10;
constexpr int LinkGap = 10;
constexpr int DotSize = 12;
constexpr int BadgeHeight = 14;
constexpr int NameSize = 14;
constexpr int LineSize = 12;
const QColor OnlineColor(0x8b, 0xc3, 0x4a);
const QColor AwayColor(0xff, 0xc1, 0x07);
const QColor BadgeColor(0xff, 0x8a, 0x00);
const QColor AvatarColor(0x45, 0x52, 0x5e);

}

void paintAvatar(QPainter &painter, const QRect &circle, const QString &name, const QPixmap &face)
{
    if (!face.isNull()) {
        const qreal ratio = painter.device()->devicePixelRatioF();
        QPixmap cut(circle.size() * ratio);
        cut.fill(Qt::transparent);
        QPainter cutter(&cut);
        cutter.setRenderHint(QPainter::Antialiasing);
        cutter.setPen(Qt::NoPen);
        cutter.setBrush(face.scaled(cut.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        cutter.drawEllipse(cut.rect());
        cutter.end();
        cut.setDevicePixelRatio(ratio);
        painter.drawPixmap(circle.topLeft(), cut);
        return;
    }
    const QString letter = name.left(name.size() > 1 && name.at(0).isHighSurrogate() ? 2 : 1).toUpper();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(AvatarColor);
    painter.drawEllipse(circle);
    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(circle.height() * 45 / 100);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(circle, Qt::AlignCenter, letter);
    painter.restore();
}

PersonRow::PersonRow(const QString &name, QWidget *parent)
    : QWidget(parent)
    , m_name(name)
{
    setFixedHeight(RowHeight);
    setMouseTracking(true);
    setAccessibleName(name);
}

void PersonRow::setStatus(const QString &status)
{
    m_status = status;
}

void PersonRow::setLine(const QString &text, const QColor &color)
{
    m_line = text;
    m_lineColor = color;
    setToolTip(text.isEmpty() ? m_name : m_name + "\n" + text);
}

void PersonRow::setLinks(const QList<Link> &links)
{
    m_links = links;
    QStringList texts;
    for (const Link &link : links) texts << link.text;
    if (!texts.isEmpty()) setToolTip(m_name + "\n" + texts.join(", "));
}

void PersonRow::setUnread(int unread)
{
    m_unread = unread;
}

void PersonRow::setFace(const QPixmap &face)
{
    m_face = face;
}

void PersonRow::setNarrow(bool narrow)
{
    m_narrow = narrow;
}

QFont PersonRow::sized(int pixels) const
{
    QFont font = this->font();
    font.setPixelSize(pixels);
    return font;
}

QList<QRect> PersonRow::linkRects() const
{
    QList<QRect> rects;
    if (m_narrow) return rects;
    const QFontMetrics metrics(sized(LineSize));
    int left = TextLeft;
    for (const Link &link : m_links) {
        const int width = std::min(metrics.horizontalAdvance(link.text), this->width() - left - 4);
        rects << QRect(left, RowHeight / 2 + 2, std::max(width, 0), metrics.height());
        left += width + LinkGap;
    }
    return rects;
}

int PersonRow::linkAt(const QPoint &point) const
{
    const QList<QRect> rects = linkRects();
    for (int i = 0; i < rects.size(); ++i)
        if (rects.at(i).adjusted(-2, -2, 2, 4).contains(point)) return i;
    return -1;
}

void PersonRow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (underMouse()) painter.fillRect(rect(), QColor(128, 128, 128, 30));

    const QRect circle(AvatarLeft, AvatarTop, AvatarSize, AvatarSize);
    const bool faded = m_status == "offline";
    painter.setOpacity(faded ? 0.7 : 1);
    paintAvatar(painter, circle, m_name, m_face);
    painter.setOpacity(1);
    if (m_status == "online" || m_status == "away") {
        const QRect dot(circle.right() + 1 - DotSize, circle.bottom() + 1 - DotSize, DotSize, DotSize);
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_status == "away" ? AwayColor : OnlineColor);
        painter.drawEllipse(dot);
    }

    const QFontMetrics metrics(sized(NameSize));
    const QFontMetrics small(sized(LineSize));
    int right = width() - 4;
    if (m_unread > 0) {
        QFont bold = font();
        bold.setBold(true);
        bold.setPixelSize(10);
        const QString count = m_unread > 99 ? QStringLiteral("99+") : QString::number(m_unread);
        const int badgeWidth = std::max(BadgeHeight, QFontMetrics(bold).horizontalAdvance(count) + 8);
        const QRect badge = m_narrow ? QRect(circle.right() + 4 - badgeWidth, circle.top() - 2, badgeWidth, BadgeHeight)
                                     : QRect(right - badgeWidth, circle.top() + 2, badgeWidth, BadgeHeight);
        painter.setPen(Qt::NoPen);
        painter.setBrush(BadgeColor);
        painter.drawRoundedRect(badge, BadgeHeight / 2.0, BadgeHeight / 2.0);
        painter.save();
        painter.setFont(bold);
        painter.setPen(Qt::white);
        painter.drawText(badge, Qt::AlignCenter, count);
        painter.restore();
        right = badge.left() - 4;
    }
    if (m_narrow) return;

    const QColor plain = palette().color(QPalette::WindowText);
    const bool second = !m_line.isEmpty() || !m_links.isEmpty();
    const QRect nameRect(TextLeft, second ? RowHeight / 2 - metrics.height() + 2 : (RowHeight - metrics.height()) / 2, right - TextLeft, metrics.height());
    painter.setOpacity(faded ? 0.6 : 1);
    painter.setPen(plain);
    painter.setFont(sized(NameSize));
    painter.drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter, metrics.elidedText(m_name, Qt::ElideRight, nameRect.width()));
    if (!m_links.isEmpty()) {
        const QList<QRect> rects = linkRects();
        for (int i = 0; i < rects.size(); ++i) {
            QFont linkFont = sized(LineSize);
            linkFont.setUnderline(i == m_hovered);
            painter.setFont(linkFont);
            painter.setPen(palette().color(QPalette::Link));
            painter.drawText(rects.at(i), Qt::AlignLeft | Qt::AlignVCenter, small.elidedText(m_links.at(i).text, Qt::ElideRight, rects.at(i).width()));
        }
    } else if (!m_line.isEmpty()) {
        const QRect lineRect(TextLeft, RowHeight / 2 + 2, width() - 4 - TextLeft, small.height());
        painter.setFont(sized(LineSize));
        painter.setPen(m_lineColor.isValid() ? m_lineColor : palette().color(QPalette::PlaceholderText));
        painter.drawText(lineRect, Qt::AlignLeft | Qt::AlignVCenter, small.elidedText(m_line, Qt::ElideRight, lineRect.width()));
    }
}

void PersonRow::mouseMoveEvent(QMouseEvent *event)
{
    const int hovered = linkAt(event->position().toPoint());
    if (hovered == m_hovered) return;
    m_hovered = hovered;
    update();
}

void PersonRow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !rect().contains(event->position().toPoint())) return;
    const int link = linkAt(event->position().toPoint());
    if (link < 0) {
        emit clicked();
        return;
    }
    const std::function<void()> open = m_links.at(link).open;
    if (open) open();
}

void PersonRow::leaveEvent(QEvent *)
{
    m_hovered = -1;
    update();
}

void PersonRow::enterEvent(QEnterEvent *)
{
    update();
}
