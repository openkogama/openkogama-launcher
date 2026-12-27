#include "personrow.h"
#include "theme.h"
#include "tilegrid.h"

#include <QHBoxLayout>
#include <QHelpEvent>
#include <QIcon>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QPushButton>
#include <QTextDocument>
#include <QToolButton>
#include <QToolTip>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int AvatarLeft = 12;
constexpr int NarrowLeft = 8;
constexpr int AvatarTop = 6;
constexpr int TextLeft = AvatarLeft + PersonRow::AvatarSize + 10;
constexpr int Side = 12;
constexpr int Inset = 6;
constexpr int ActionSize = 22;
constexpr int ActionGap = 4;
constexpr int ActionIcon = 12;
constexpr int BadgeHeight = 16;
constexpr int BadgePadding = 4;
constexpr int Visible = 40;
constexpr int DotOut = 2;
constexpr qreal Gap = 2;
constexpr qreal HeadShare = 0.92;
constexpr int LineOnPicture = 215;
constexpr qreal PictureShape = 1.1;

QRect drawnPart(const QImage &picture)
{
    int left = picture.width(), top = picture.height(), right = -1, bottom = -1;
    for (int y = 0; y < picture.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(picture.constScanLine(y));
        for (int x = 0; x < picture.width(); ++x) {
            if (qAlpha(line[x]) < Visible) continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = y;
        }
    }
    return right < left ? picture.rect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

QPixmap headOf(const QPixmap &face, int size, qreal ratio)
{
    const QString key = QStringLiteral("head-%1-%2-%3").arg(face.cacheKey()).arg(size).arg(ratio);
    QPixmap head;
    if (face.isNull() || QPixmapCache::find(key, &head)) return head;
    const QImage picture = face.toImage().convertToFormat(QImage::Format_ARGB32);
    const QRect part = drawnPart(picture);
    const qreal scale = std::min({HeadShare * size / std::sqrt(qreal(part.width()) * part.height()), qreal(size) / part.width(), qreal(size) / part.height()});
    const QSize shown = (QSizeF(part.size()) * scale * ratio).toSize();
    head = QPixmap(QSize(size, size) * ratio);
    head.fill(Qt::transparent);
    QPainter(&head).drawImage((head.width() - shown.width()) / 2, (head.height() - shown.height()) / 2,
        picture.copy(part).scaled(shown, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    head.setDevicePixelRatio(ratio);
    QPixmapCache::insert(key, head);
    return head;
}

QPixmap fadedPicture(const QPixmap &picture, const QSize &size, qreal ratio)
{
    const QSize shown(std::min(size.width(), int(size.height() * PictureShape)), size.height());
    const int left = size.width() - shown.width();
    QPixmap faded(size * ratio);
    faded.setDevicePixelRatio(ratio);
    faded.fill(Qt::transparent);
    QLinearGradient fade(left, 0, size.width(), 0);
    for (const auto &[at, alpha] : {std::pair(0.0, 0), std::pair(0.3, 35), std::pair(0.65, 200), std::pair(1.0, 255)}) fade.setColorAt(at, QColor(0, 0, 0, alpha));
    QPainter painter(&faded);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fade);
    painter.drawRoundedRect(QRectF(QPointF(), size), Theme::corner(), Theme::corner());
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    QPixmap cover = TileGrid::cover(picture.copy(picture.rect().adjusted(picture.width() / 2, 0, 0, 0)), shown * ratio);
    cover.setDevicePixelRatio(ratio);
    painter.drawPixmap(left, 0, cover);
    return faded;
}

}

void paintStatus(QPainter &painter, const QRectF &circle, const QString &status)
{
    QPainterPath shape, hole;
    shape.addEllipse(circle);
    const qreal size = circle.width();
    if (status == "away") hole.addEllipse(circle.translated(-size * 0.3, -size * 0.3).adjusted(size * 0.08, size * 0.08, -size * 0.08, -size * 0.08));
    else if (status != "online") hole.addEllipse(circle.adjusted(size * 0.27, size * 0.27, -size * 0.27, -size * 0.27));
    painter.fillPath(shape.subtracted(hole), QColor(Theme::color(status == "online" || status == "away" ? status : QStringLiteral("offline"))));
}

void paintAvatar(QPainter &painter, const QRect &square, const QList<QPixmap> &faces, const QString &status)
{
    const qreal ratio = painter.device()->devicePixelRatioF();
    const int size = square.width();
    QPixmap layer((QSizeF(size + DotOut, size + DotOut) * ratio).toSize());
    layer.setDevicePixelRatio(ratio);
    layer.fill(Qt::transparent);
    QPainter cut(&layer);
    cut.setRenderHint(QPainter::Antialiasing);
    if (faces.size() > 1) {
        const int part = size * 11 / 16;
        const QPointF front(size - part, size - part);
        const QPixmap head = headOf(faces.at(1), part, ratio);
        cut.drawPixmap(0, 0, headOf(faces.at(0), part, ratio));
        cut.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        for (int angle = 0; angle < 360; angle += 30) cut.drawPixmap(front + Gap * QPointF(std::cos(angle * M_PI / 180), std::sin(angle * M_PI / 180)), head);
        cut.setCompositionMode(QPainter::CompositionMode_SourceOver);
        cut.drawPixmap(front, head);
    } else {
        cut.drawPixmap(0, 0, headOf(faces.value(0), size, ratio));
    }
    if (!status.isEmpty()) {
        const qreal dot = size >= PersonRow::AvatarSize ? 10 : 8;
        const QRectF circle(size + DotOut - dot, size + DotOut - dot, dot, dot);
        QPainterPath ring;
        ring.addEllipse(circle.adjusted(-Gap, -Gap, Gap, Gap));
        cut.setCompositionMode(QPainter::CompositionMode_Clear);
        cut.fillPath(ring, Qt::black);
        cut.setCompositionMode(QPainter::CompositionMode_SourceOver);
        paintStatus(cut, circle, status);
    }
    cut.end();
    painter.drawPixmap(square.topLeft(), layer);
}

void paintBadge(QPainter &painter, const QPoint &right, const QString &text)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QFont bold = painter.font();
    bold.setBold(true);
    const int width = std::max(BadgeHeight, QFontMetrics(bold).horizontalAdvance(text) + BadgePadding * 2);
    const QRect badge(right.x() - width, right.y() - BadgeHeight / 2, width, BadgeHeight);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(Theme::color("badge")));
    painter.drawRoundedRect(badge, BadgeHeight / 2.0, BadgeHeight / 2.0);
    painter.setFont(bold);
    painter.setPen(Qt::white);
    painter.drawText(badge, Qt::AlignCenter, text);
    painter.restore();
}

QIcon joinIcon(bool plain, int size, qreal ratio)
{
    QIcon icon(Theme::glyph("play", plain ? QColor(Theme::color("text")) : Qt::white, size, ratio));
    icon.addPixmap(Theme::glyph("play", Qt::white, size, ratio), QIcon::Active);
    return icon;
}

PersonRow::PersonRow(const QString &name, QWidget *parent)
    : QWidget(parent)
    , m_name(name)
    , m_actions(new QHBoxLayout(this))
{
    setFixedHeight(RowHeight);
    setAttribute(Qt::WA_Hover);
    setAccessibleName(name);
    m_actions->setContentsMargins(0, 0, Side, 0);
    m_actions->setSpacing(ActionGap);
    m_actions->addStretch();
}

void PersonRow::setFaces(const QList<QPixmap> &faces)
{
    m_faces = faces;
}

void PersonRow::setFaceless()
{
    m_faceless = true;
}

void PersonRow::setPicture(const QPixmap &picture)
{
    m_picture = picture;
}

void PersonRow::setStatus(const QString &status)
{
    m_status = status;
}

void PersonRow::setLine(const QString &line)
{
    m_line = line;
    setAccessibleDescription(line);
}

void PersonRow::setActions(const QList<Action> &actions)
{
    for (const Action &action : actions) {
        QAbstractButton *button = nullptr;
        if (action.kind == Kind::Word) {
            button = new QPushButton(action.text, this);
            button->setObjectName("rowWord");
            m_tall = true;
        } else {
            const bool join = action.kind == Kind::Join, plain = m_picture.isNull();
            auto *tool = new QToolButton(this);
            tool->setAutoRaise(true);
            button = tool;
            button->setObjectName(join ? "rowJoin" : "rowTool");
            button->setProperty("plain", plain);
            button->setIcon(join ? joinIcon(plain, ActionIcon, devicePixelRatioF()) : Theme::toolIcon(action.icon, ActionIcon));
            button->setIconSize(QSize(ActionIcon, ActionIcon));
            button->setFixedSize(ActionSize, ActionSize);
            button->setToolTip(Qt::convertFromPlainText(action.text));
        }
        button->setAccessibleName(action.text);
        button->setFocusPolicy(Qt::NoFocus);
        connect(button, &QAbstractButton::clicked, this, action.run);
        m_actions->addWidget(button);
    }
    if (m_tall) {
        delete m_actions->takeAt(0);
        m_actions->addStretch();
        m_actions->setContentsMargins(TextLeft, AvatarTop + fontMetrics().height() + ActionGap, Side - (ActionSize - ActionIcon) / 2, AvatarTop);
        setFixedHeight(TallHeight);
    } else {
        m_actionsWidth = int(actions.size()) * (ActionSize + ActionGap);
    }
}

void PersonRow::setBadge(const QString &badge)
{
    m_badge = badge;
}

void PersonRow::setNarrow(bool narrow)
{
    m_narrow = narrow;
    if (!narrow) return;
    for (QAbstractButton *button : findChildren<QAbstractButton *>()) button->hide();
}

void PersonRow::setOpen(bool open)
{
    if (open == m_open) return;
    m_open = open;
    update();
}

bool PersonRow::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip && toolTip().isEmpty() && (m_narrow || m_cut)) {
        QToolTip::showText(static_cast<QHelpEvent *>(event)->globalPos(), Qt::convertFromPlainText(m_line.isEmpty() ? m_name : m_name + "\n" + m_line), this);
        return true;
    }
    return QWidget::event(event);
}

void PersonRow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const int inset = m_narrow ? Inset / 2 : Inset;
    const QRect area = rect().adjusted(inset, 1, -inset, -1);
    const bool pictured = !m_picture.isNull() && !m_narrow;
    if (pictured) {
        if (m_faded.deviceIndependentSize().toSize() != area.size() || m_faded.devicePixelRatio() != devicePixelRatioF())
            m_faded = fadedPicture(m_picture, area.size(), devicePixelRatioF());
        painter.drawPixmap(area.topLeft(), m_faded);
    }
    if (underMouse() || m_open) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::shade(m_open ? 18 : 10));
        painter.drawRoundedRect(area, Theme::corner(), Theme::corner());
    }
    const bool offline = m_status == "offline";
    const QRect square(m_narrow ? NarrowLeft : AvatarLeft, AvatarTop, AvatarSize, AvatarSize);
    const int left = m_faceless ? AvatarLeft : TextLeft;
    if (!m_faceless) {
        painter.setOpacity(offline ? 0.5 : 1);
        paintAvatar(painter, square, m_faces, offline ? QString() : m_status);
        painter.setOpacity(1);
    }
    if (!m_badge.isEmpty()) paintBadge(painter, QPoint(square.right() + 6, square.top() + 4), m_badge);
    if (m_narrow) return;

    const int right = width() - Side - m_actionsWidth;
    QFont title = font();
    title.setBold(true);
    const QFontMetrics metrics(title), small(font());
    const bool alone = m_line.isEmpty() && !m_tall;
    QRect row(left, alone ? (height() - metrics.height()) / 2 : square.center().y() + 1 - metrics.height(), right - left, metrics.height());
    if (m_tall) row.moveTop(AvatarTop);
    painter.setFont(title);
    painter.setPen(QColor(Theme::color(offline && m_badge.isEmpty() ? "muted" : "text")));
    painter.drawText(row, Qt::AlignLeft | Qt::AlignVCenter, metrics.elidedText(m_name, Qt::ElideRight, row.width()));
    m_cut = metrics.horizontalAdvance(m_name) > row.width() || small.horizontalAdvance(m_line) > row.width();
    if (m_line.isEmpty() || m_tall) return;
    row = QRect(left, row.bottom() + 1, row.width(), small.height());
    QColor second(Theme::color(pictured ? "text" : "muted"));
    if (pictured) second.setAlpha(LineOnPicture);
    painter.setFont(font());
    painter.setPen(second);
    painter.drawText(row, Qt::AlignLeft | Qt::AlignVCenter, small.elidedText(m_line, Qt::ElideRight, row.width()));
}

void PersonRow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) emit clicked();
}
