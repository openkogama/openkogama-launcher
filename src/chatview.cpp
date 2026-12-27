#include "chatview.h"
#include "emotes.h"
#include "personrow.h"
#include "social.h"
#include "theme.h"

#include <QAbstractTextDocumentLayout>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStyleOptionButton>
#include <QTextFrame>
#include <QTextTable>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int NearEnd = 30;
constexpr int ChipHeight = 22;
constexpr int ChipPadding = 6;
constexpr int ChipGap = 4;
constexpr int LabelGap = 8;
constexpr int CardGap = 4;
constexpr QColor Turquoise(0x3a, 0x7a, 0x80);
constexpr QColor TurquoiseTint(0x3a, 0x7a, 0x80, 110);

}

ChatView::ChatView(Social *social, int width)
    : m_social(social)
    , m_plain(new QPushButton(this))
    , m_primary(new QPushButton(this))
{
    setObjectName("chatMessages");
    setFrameShape(QFrame::NoFrame);
    setOpenLinks(false);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setLineWrapMode(QTextEdit::FixedPixelWidth);
    setLineWrapColumnOrWidth(width);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setContextMenuPolicy(Qt::CustomContextMenu);
    document()->setDocumentMargin(Margin);
    m_primary->setProperty("primary", true);
    for (QPushButton *button : {m_plain, m_primary}) {
        button->setObjectName("cardButton");
        button->hide();
    }
    connect(horizontalScrollBar(), &QScrollBar::rangeChanged, this, [this]() { horizontalScrollBar()->setMaximum(0); });
}

int ChatView::textWidth() const
{
    return lineWrapColumnOrWidth() - Margin - Indent - RightMargin;
}

bool ChatView::atEnd() const
{
    return verticalScrollBar()->maximum() - verticalScrollBar()->value() < NearEnd;
}

void ChatView::toEnd()
{
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void ChatView::setPicture(const QString &name, const QPixmap &picture)
{
    document()->addResource(QTextDocument::ImageResource, QUrl(name), picture);
}

QPushButton *ChatView::buttonWith(const QString &text, bool primary) const
{
    QPushButton *button = primary ? m_primary : m_plain;
    button->setText(QString(text).replace('&', "&&"));
    button->ensurePolished();
    button->resize(button->sizeHint());
    return button;
}

QSize ChatView::buttonSize(const QString &text, bool primary) const
{
    return buttonWith(text, primary)->size();
}

QPixmap ChatView::drawButton(const QString &text, bool primary, QStyle::State state) const
{
    const QPushButton *button = buttonWith(text, primary);
    QStyleOptionButton option;
    option.initFrom(button);
    option.rect = button->rect();
    option.text = button->text();
    option.state = QStyle::State_Enabled | state;
    QPixmap pixmap(button->size() * devicePixelRatioF());
    pixmap.setDevicePixelRatio(devicePixelRatioF());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setFont(button->font());
    button->style()->drawControl(QStyle::CE_PushButton, &option, &painter, button);
    return pixmap;
}

QString ChatView::buttonTo(const QString &link, const QString &text, bool primary)
{
    m_buttons.insert(link, {text, primary});
    setPicture("button:" + link, drawButton(text, primary, QStyle::State_None));
    return "<a href=\"" + link + "\"><img src=\"button:" + link + "\"></a>";
}

QString ChatView::chipTo(const QString &link, const QString &emote, int count, bool mine)
{
    QFont bold = font();
    bold.setBold(true);
    const QString number = QString::number(count);
    const QRectF chip(0, 0, ChipPadding * 2 + Emotes::Small + ChipGap + QFontMetrics(bold).horizontalAdvance(number), ChipHeight);
    QPixmap pixmap((chip.size() + QSizeF(ChipGap, 0)).toSize() * devicePixelRatioF());
    pixmap.setDevicePixelRatio(devicePixelRatioF());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(mine ? Turquoise : QColor(Theme::color("border")));
    painter.setBrush(mine ? TurquoiseTint : QColor(Theme::color("button")));
    painter.drawRoundedRect(chip.adjusted(0.5, 0.5, -0.5, -0.5), Theme::corner(), Theme::corner());
    painter.drawPixmap(ChipPadding, (ChipHeight - Emotes::Small) / 2, Emotes::picture(emote, Emotes::Small, devicePixelRatioF()));
    painter.setFont(bold);
    painter.setPen(QColor(Theme::color(mine ? "text" : "muted")));
    painter.drawText(chip.adjusted(ChipPadding + Emotes::Small + ChipGap, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, number);
    painter.end();
    setPicture("chip:" + link, pixmap);
    return "<a href=\"" + link + "\"><img src=\"chip:" + link + "\"></a>";
}

void ChatView::showHtml(const QString &html, const QList<Row> &rows)
{
    m_rows = rows;
    m_starts.clear();
    m_dividers.clear();
    m_cards.clear();
    m_row = -1;
    hover({});
    setHtml(html);
    QTextCursor cursor(document());
    int row = -1;
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        bool marked = false;
        for (auto piece = block.begin(); !piece.atEnd(); ++piece) {
            for (const QString &name : piece.fragment().charFormat().anchorNames()) {
                if (name.startsWith("day")) {
                    m_dividers.append({block, name == "day.new"});
                    row = -1;
                } else if (name.startsWith("row.")) {
                    row = name.section('.', 1).toInt();
                    marked = true;
                    if (!m_starts.contains(row)) m_starts.insert(row, block);
                }
            }
        }
        block.setUserState(row);
        if (marked) {
            cursor.setPosition(block.position());
            cursor.deleteChar();
        }
        if (!block.text().isEmpty() || QTextCursor(block).currentFrame() != document()->rootFrame()) continue;
        QTextBlockFormat thin = block.blockFormat();
        thin.setLineHeight(1, QTextBlockFormat::FixedHeight);
        cursor.setPosition(block.position());
        cursor.setBlockFormat(thin);
    }
    for (QTextFrame *card : document()->rootFrame()->childFrames()) {
        if (!qobject_cast<QTextTable *>(card)) continue;
        QTextFrameFormat format = card->frameFormat();
        format.setLeftMargin(Indent);
        format.setTopMargin(CardGap);
        format.setBottomMargin(CardGap);
        card->setFrameFormat(format);
        m_cards.append(card);
    }
    m_content = 0;
    settle();
}

void ChatView::settle()
{
    QTextFrame *root = document()->rootFrame();
    QTextFrameFormat format = root->frameFormat();
    if (m_content == 0) {
        format.setTopMargin(Margin);
        root->setFrameFormat(format);
        m_content = int(std::ceil(document()->size().height()));
    }
    const int top = Margin + std::max(0, viewport()->height() - m_content);
    if (int(format.topMargin()) == top) return;
    format.setTopMargin(top);
    root->setFrameFormat(format);
}

QRectF ChatView::cardRect(QTextFrame *card) const
{
    const QTextTableCellFormat first = static_cast<QTextTable *>(card)->cellAt(0, 0).format().toTableCellFormat();
    return document()->documentLayout()->frameBoundingRect(card).translated(-first.leftPadding(), -first.topPadding()).adjusted(0, 0, -Indent, -CardGap * 2);
}

QRect ChatView::rowOf(int row) const
{
    QRectF area;
    for (QTextBlock block = m_starts.value(row); block.isValid() && block.userState() == row; block = block.next()) {
        QTextFrame *frame = QTextCursor(block).currentFrame();
        while (frame->parentFrame() && frame->parentFrame() != document()->rootFrame()) frame = frame->parentFrame();
        area |= frame == document()->rootFrame() ? document()->documentLayout()->blockBoundingRect(block) : cardRect(frame);
    }
    return QRect(0, int(area.top()) - verticalScrollBar()->value() - 2, viewport()->width(), int(std::ceil(area.height())) + 4);
}

int ChatView::rowUnder(const QPoint &point) const
{
    const int row = cursorForPosition(point).block().userState();
    return row >= 0 && rowOf(row).contains(point) ? row : -1;
}

bool ChatView::overTime(const QPoint &point) const
{
    const int row = rowUnder(point);
    if (row < 0) return false;
    if (!m_rows.at(row).first) return point.x() < Margin + FaceSize;
    const QRectF name = document()->documentLayout()->blockBoundingRect(m_starts.value(row));
    return point.y() < name.bottom() - verticalScrollBar()->value() && point.x() > Margin + FaceSize;
}

int ChatView::newTop() const
{
    for (const Divider &divider : m_dividers)
        if (divider.fresh) return int(document()->documentLayout()->blockBoundingRect(divider.block).top()) - Margin;
    return -1;
}

void ChatView::track(const QPoint &point)
{
    const int row = viewport()->rect().contains(point) ? rowUnder(point) : -1;
    if (row == m_row) return;
    m_row = row;
    viewport()->update();
}

void ChatView::hover(const QString &link)
{
    if (link == m_link) return;
    m_link = link;
    m_pressed = false;
    viewport()->update();
}

QRect ChatView::linkRect() const
{
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        for (auto piece = block.begin(); !piece.atEnd(); ++piece) {
            if (piece.fragment().charFormat().anchorHref() != m_link) continue;
            const int start = piece.fragment().position() - block.position();
            const QTextLine line = block.layout()->lineForTextPosition(start);
            if (!line.isValid()) return {};
            const QPointF origin = document()->documentLayout()->blockBoundingRect(block).topLeft();
            const int left = int(origin.x() + line.cursorToX(start));
            const int right = int(origin.x() + line.cursorToX(start + piece.fragment().length()));
            const int bottom = int(origin.y() + line.y() + line.ascent()) - verticalScrollBar()->value();
            const bool chip = !m_buttons.contains(m_link);
            const int height = chip ? ChipHeight : m_plain->sizeHint().height();
            return QRect(left, bottom - height, right - left - (chip ? ChipGap : 0), height);
        }
    }
    return {};
}

QVariant ChatView::loadResource(int type, const QUrl &url)
{
    return url.scheme() == "emote" ? QVariant(Emotes::resource(url, devicePixelRatioF())) : QTextBrowser::loadResource(type, url);
}

QMimeData *ChatView::createMimeDataFromSelection() const
{
    static const QRegularExpression gaps("\\n{2,}");
    auto *data = new QMimeData;
    data->setText(Emotes::textOf(textCursor()).replace(gaps, "\n").trimmed());
    return data;
}

void ChatView::mouseMoveEvent(QMouseEvent *event)
{
    QTextBrowser::mouseMoveEvent(event);
    track(event->position().toPoint());
    const QString link = anchorAt(event->position().toPoint());
    viewport()->setCursor(link.isEmpty() ? Qt::IBeamCursor : Qt::ArrowCursor);
    hover(link);
}

void ChatView::mousePressEvent(QMouseEvent *event)
{
    QTextBrowser::mousePressEvent(event);
    m_pressed = event->button() == Qt::LeftButton && !m_link.isEmpty();
    viewport()->update();
}

void ChatView::mouseReleaseEvent(QMouseEvent *event)
{
    m_pressed = false;
    viewport()->update();
    QTextBrowser::mouseReleaseEvent(event);
}

void ChatView::leaveEvent(QEvent *event)
{
    QTextBrowser::leaveEvent(event);
    hover({});
    track({-1, -1});
}

void ChatView::resizeEvent(QResizeEvent *event)
{
    const bool end = atEnd();
    QTextBrowser::resizeEvent(event);
    settle();
    if (end) toEnd();
}

void ChatView::scrollContentsBy(int dx, int dy)
{
    QTextBrowser::scrollContentsBy(dx, dy);
    if (m_row >= 0) track(viewport()->mapFromGlobal(QCursor::pos()));
}

void ChatView::paintEvent(QPaintEvent *event)
{
    if (m_row >= 0) QPainter(viewport()).fillRect(rowOf(m_row), Theme::shade(10));
    QTextBrowser::paintEvent(event);
    QPainter painter(viewport());
    const int scrolled = verticalScrollBar()->value();
    painter.setPen(QColor(Theme::color("border")));
    for (QTextFrame *card : std::as_const(m_cards))
        painter.drawRect(QRectF(cardRect(card).toRect().translated(0, -scrolled)).adjusted(0.5, 0.5, -0.5, -0.5));
    for (auto start = m_starts.cbegin(); start != m_starts.cend(); ++start) {
        const Row &row = m_rows.at(start.key());
        const QRectF line = document()->documentLayout()->blockBoundingRect(start.value());
        const QRect face(Margin, int(line.top()) - scrolled + 2, FaceSize, FaceSize);
        if (row.first) {
            if (face.intersects(event->rect())) paintAvatar(painter, face, {m_social->faceOf(row.sender)});
        } else if (start.key() == m_row) {
            painter.setPen(QColor(Theme::color("muted")));
            painter.drawText(QRect(0, face.top() - 2, face.right() + 1, fontMetrics().height()), Qt::AlignRight | Qt::AlignVCenter, row.time);
        }
    }
    for (const Divider &divider : std::as_const(m_dividers)) {
        const QRectF area = document()->documentLayout()->blockBoundingRect(divider.block);
        const QTextLine text = divider.block.layout()->lineAt(0);
        const QRectF label = text.naturalTextRect();
        const int middle = int(area.top() + text.y() + text.height() / 2) - scrolled;
        const int right = lineWrapColumnOrWidth() - RightMargin;
        const QColor color(Theme::color(divider.fresh ? "fresh" : "separator"));
        painter.fillRect(QRect(QPoint(Margin, middle), QPoint(int(area.left() + label.left()) - LabelGap - 1, middle)), color);
        painter.fillRect(QRect(QPoint(int(area.left() + label.right()) + LabelGap + 1, middle), QPoint(right - 1, middle)), color);
    }
    if (m_link.isEmpty()) return;
    const QRect link = linkRect();
    if (const auto [text, primary] = m_buttons.value(m_link); !text.isEmpty())
        painter.drawPixmap(link.topLeft(), drawButton(text, primary, m_pressed ? QStyle::State_Sunken | QStyle::State_MouseOver : QStyle::State_MouseOver));
    else if (!link.isEmpty())
        painter.fillRect(link, Theme::shade(m_pressed ? 40 : 24));
}
