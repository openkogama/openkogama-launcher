#include "chatwindow.h"
#include "chatinput.h"
#include "emotepicker.h"
#include "emotes.h"
#include "friendspanel.h"
#include "languages.h"
#include "links.h"
#include "personrow.h"
#include "settings.h"
#include "social.h"
#include "theme.h"
#include "tunnel.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonObject>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStyle>
#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int HeaderHeight = 40;
constexpr int InputHeight = 60;
constexpr int MessagesMin = 200;
constexpr int MessagesMax = 340;
constexpr int HeaderAvatar = 24;
constexpr int TextLimit = 1000;
constexpr int ReasonLimit = 300;
constexpr int PictureWidth = 196;
constexpr int PictureHeight = 88;
constexpr int NearEnd = 30;
constexpr int FaceSize = 28;
constexpr int FaceColumn = FaceSize + 8;
constexpr qint64 GroupGap = 7 * 60;
constexpr int ChipHeight = 22;
constexpr int ChipPadding = 5;
constexpr int EmoteButton = 28;
constexpr QSize ReactButton(28, 24);
constexpr QColor Turquoise(0x3a, 0x7a, 0x80);

qint64 idOf(const QJsonValue &message)
{
    return message.toObject().value("id").toInteger();
}

QPixmap avatarOf(const QString &name, const QPixmap &face, qreal ratio)
{
    QPixmap pixmap(QSize(HeaderAvatar, HeaderAvatar) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    paintAvatar(painter, QRect(0, 0, HeaderAvatar, HeaderAvatar), name, face);
    return pixmap;
}

QImage cropped(const QByteArray &bytes)
{
    QImage image;
    if (!image.loadFromData(bytes)) return {};
    image = image.scaled(PictureWidth, PictureHeight, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    return image.copy((image.width() - PictureWidth) / 2, (image.height() - PictureHeight) / 2, PictureWidth, PictureHeight);
}

QString timeText(const QDateTime &time, const QString &format)
{
    return QLocale(Languages::current()).toString(time, format).toHtmlEscaped();
}

QPixmap chip(const QString &emote, int count, bool mine, QFont font, qreal ratio)
{
    font.setPixelSize(12);
    font.setBold(true);
    const QString number = QString::number(count);
    const int width = ChipPadding * 3 + Emotes::Small + QFontMetrics(font).horizontalAdvance(number);
    QPixmap pixmap(QSize(width, ChipHeight) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(QColor(Theme::color("chat-card")));
    QPainter painter(&pixmap);
    if (mine) {
        QColor tint = Turquoise;
        tint.setAlpha(90);
        painter.fillRect(0, 0, width, ChipHeight, tint);
        painter.setPen(Turquoise);
        painter.drawRect(0, 0, width - 1, ChipHeight - 1);
    }
    painter.drawPixmap(ChipPadding, (ChipHeight - Emotes::Small) / 2, Emotes::picture(emote, Emotes::Small, ratio));
    painter.setFont(font);
    painter.setPen(QColor(Theme::color(mine ? "chat-mine" : "chat-text")));
    painter.drawText(QRect(ChipPadding * 2 + Emotes::Small, 0, width, ChipHeight), Qt::AlignLeft | Qt::AlignVCenter, number);
    return pixmap;
}

struct Sender
{
    qint64 id;
    QString name;
};

class ChatView : public QTextBrowser
{
public:
    explicit ChatView(Social *social)
        : m_social(social)
    {
    }

    QRect rowOf(int message) const
    {
        QRectF row;
        for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
            if (block.userState() != message) continue;
            QTextFrame *frame = QTextCursor(block).currentFrame();
            row |= frame == document()->rootFrame() ? document()->documentLayout()->blockBoundingRect(block)
                                                    : document()->documentLayout()->frameBoundingRect(frame);
        }
        return QRect(0, int(row.top()) - verticalScrollBar()->value() - 1, viewport()->width(), int(std::ceil(row.height())) + 3);
    }

    int messageUnder(const QPoint &point) const
    {
        const int message = cursorForPosition(point).block().userState();
        return message >= 0 && rowOf(message).contains(point) ? message : -1;
    }

    void track(const QPoint &point)
    {
        const int message = viewport()->rect().contains(point) ? messageUnder(point) : -1;
        if (message == m_row) return;
        m_row = message;
        viewport()->update();
    }

    int newTop() const
    {
        return m_new.isValid() ? int(document()->documentLayout()->blockBoundingRect(m_new).top()) : -1;
    }

    void showHtml(const QString &html, const QList<Sender> &senders)
    {
        m_faces.clear();
        m_new = {};
        m_row = -1;
        hover({});
        setHtml(html);
        QTextDocument *text = document();
        QTextCursor cursor(text);
        int message = -1;
        for (QTextBlock block = text->begin(); block.isValid(); block = block.next()) {
            bool marked = false;
            for (auto piece = block.begin(); !piece.atEnd(); ++piece) {
                for (const QString &name : piece.fragment().charFormat().anchorNames()) {
                    if (name == "new") m_new = block;
                    if (!name.startsWith('m')) continue;
                    marked = true;
                    message = name.section('.', 0, 0).mid(1).toInt();
                    const int face = name.section('.', 1).toInt();
                    if (face >= 0) m_faces.append({block, senders.at(face)});
                }
            }
            block.setUserState(block.blockFormat().alignment() & Qt::AlignHCenter ? -1 : message);
            if (!marked) continue;
            cursor.setPosition(block.position());
            cursor.deleteChar();
        }
        for (QTextFrame *card : text->rootFrame()->childFrames()) {
            QTextFrameFormat format = card->frameFormat();
            format.setLeftMargin(FaceColumn);
            card->setFrameFormat(format);
        }
    }

protected:
    void mouseMoveEvent(QMouseEvent *event) override
    {
        QTextBrowser::mouseMoveEvent(event);
        track(event->position().toPoint());
        const QString anchor = anchorAt(event->position().toPoint());
        viewport()->setCursor(anchor.isEmpty() ? Qt::IBeamCursor : Qt::ArrowCursor);
        if (anchor != m_anchor) hover(anchor);
    }

    void leaveEvent(QEvent *event) override
    {
        QTextBrowser::leaveEvent(event);
        hover({});
        track({-1, -1});
    }

    void scrollContentsBy(int dx, int dy) override
    {
        QTextBrowser::scrollContentsBy(dx, dy);
        if (m_row >= 0) track(viewport()->mapFromGlobal(QCursor::pos()));
    }

    QVariant loadResource(int type, const QUrl &url) override
    {
        return url.scheme() == "emote" ? QVariant(Emotes::resource(url, devicePixelRatioF())) : QTextBrowser::loadResource(type, url);
    }

    QMimeData *createMimeDataFromSelection() const override
    {
        static const QRegularExpression gaps("\\n{2,}");
        auto *data = new QMimeData;
        data->setText(Emotes::textOf(textCursor()).replace(gaps, "\n").trimmed());
        return data;
    }

    void paintEvent(QPaintEvent *event) override
    {
        if (m_row >= 0) QPainter(viewport()).fillRect(rowOf(m_row), Theme::dark() ? QColor(255, 255, 255, 14) : QColor(0, 0, 0, 12));
        QTextBrowser::paintEvent(event);
        QPainter painter(viewport());
        const int scrolled = verticalScrollBar()->value();
        for (const auto &[block, sender] : std::as_const(m_faces)) {
            const QRectF line = document()->documentLayout()->blockBoundingRect(block);
            const QRect circle(int(document()->documentMargin()), int(line.top()) - scrolled + 2, FaceSize, FaceSize);
            if (circle.intersects(event->rect())) paintAvatar(painter, circle, sender.name, m_social->faceOf(sender.id));
        }
        if (m_new.isValid()) {
            const QRectF row = document()->documentLayout()->blockBoundingRect(m_new);
            const QTextLine text = m_new.layout()->lineAt(0);
            const int middle = int(row.top() + text.y() + text.height() / 2) - scrolled;
            const int left = int(row.left() + text.naturalTextRect().left()) - 8;
            const int right = int(row.left() + text.naturalTextRect().right()) + 8;
            const QColor line(Theme::color("chat-new"));
            painter.fillRect(QRect(QPoint(8, middle), QPoint(left, middle)), line);
            painter.fillRect(QRect(QPoint(right, middle), QPoint(viewport()->width() - 9, middle)), line);
        }
        if (m_anchor.startsWith("react:")) painter.fillRect(chipRect(), Theme::dark() ? QColor(255, 255, 255, 45) : QColor(0, 0, 0, 30));
    }

private:
    QTextCursor anchorText() const
    {
        for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
            for (auto piece = block.begin(); !piece.atEnd(); ++piece) {
                if (piece.fragment().charFormat().anchorHref() != m_anchor) continue;
                QTextCursor cursor(document());
                cursor.setPosition(piece.fragment().position());
                cursor.setPosition(piece.fragment().position() + piece.fragment().length(), QTextCursor::KeepAnchor);
                return cursor;
            }
        }
        return {};
    }

    QRect chipRect() const
    {
        const QTextCursor text = anchorText();
        if (text.isNull()) return {};
        const QTextBlock block = document()->findBlock(text.selectionStart());
        const QTextLine line = block.layout()->lineForTextPosition(text.selectionStart() - block.position());
        if (!line.isValid()) return {};
        const QPointF origin = document()->documentLayout()->blockBoundingRect(block).topLeft();
        const int left = int(origin.x() + line.cursorToX(text.selectionStart() - block.position()));
        const int right = int(origin.x() + line.cursorToX(text.selectionEnd() - block.position()));
        return QRect(left, int(origin.y() + line.y() + line.ascent()) - ChipHeight - verticalScrollBar()->value(), right - left, ChipHeight);
    }

    void hover(const QString &anchor)
    {
        m_anchor = anchor;
        QList<ExtraSelection> lit;
        if (!anchor.isEmpty() && !anchor.startsWith("react:")) {
            ExtraSelection link;
            link.cursor = anchorText();
            link.format.setForeground(QColor(Theme::color("chat-mine")));
            link.format.setFontUnderline(true);
            lit.append(link);
        }
        setExtraSelections(lit);
        viewport()->update();
    }

    QString m_anchor;
    int m_row = -1;
    Social *m_social;
    QTextBlock m_new;
    QList<std::pair<QTextBlock, Sender>> m_faces;
};

}

ChatWindow::ChatWindow(qint64 chat, Social *social, FriendsPanel *friends, std::function<Place(const QString &)> placeOf, QWidget *parent)
    : QFrame(parent)
    , m_social(social)
    , m_friends(friends)
    , m_placeOf(std::move(placeOf))
    , m_chat(chat)
    , m_header(new QFrame)
    , m_avatar(new QLabel)
    , m_name(new QLabel)
    , m_menu(new QToolButton)
    , m_minimize(new QToolButton)
    , m_close(new QToolButton)
    , m_join(new QPushButton)
    , m_view(new ChatView(social))
    , m_error(new QLabel)
    , m_emote(new QToolButton)
    , m_react(new QToolButton(m_view->viewport()))
    , m_picker(new EmotePicker(this))
    , m_input(new ChatInput(EmoteButton + 8))
{
    setObjectName("chatWindow");
    setFixedSize(Width, HeaderHeight + MessagesMin + InputHeight);
    m_header->setObjectName("chatHeader");
    m_header->setFixedHeight(HeaderHeight);
    m_header->installEventFilter(this);
    m_name->setObjectName("chatName");
    m_name->setTextFormat(Qt::PlainText);
    m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_menu->setIcon(QIcon(":/settings.svg"));
    m_minimize->setIcon(QIcon(":/icons/compress.svg"));
    m_close->setObjectName("chatClose");
    m_close->setText(QString(QChar(0x00d7)));
    for (QToolButton *button : {m_menu, m_minimize, m_close}) {
        button->setIconSize(QSize(12, 12));
        button->setFocusPolicy(Qt::NoFocus);
    }
    auto *head = new QHBoxLayout(m_header);
    head->setContentsMargins(8, 0, 4, 0);
    head->setSpacing(2);
    head->addWidget(m_avatar);
    head->addSpacing(6);
    head->addWidget(m_name, 1);
    head->addWidget(m_menu);
    head->addWidget(m_minimize);
    head->addWidget(m_close);

    m_join->setObjectName("chatJoin");
    m_join->setFocusPolicy(Qt::NoFocus);
    m_view->setObjectName("chatMessages");
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setOpenLinks(false);
    m_view->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->viewport()->installEventFilter(this);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->document()->setDocumentMargin(10);
    m_error->setObjectName("chatError");
    m_error->setTextFormat(Qt::PlainText);
    m_error->setWordWrap(true);
    m_error->hide();
    m_input->setObjectName("chatInput");
    m_input->setFixedHeight(InputHeight);
    m_input->setFrameShape(QFrame::NoFrame);
    m_input->setTabChangesFocus(true);
    m_input->installEventFilter(this);
    m_emote->setObjectName("chatEmote");
    m_emote->setIconSize(QSize(18, 18));
    m_emote->setFixedSize(EmoteButton, EmoteButton);
    m_react->setObjectName("chatReact");
    m_react->setIconSize(QSize(14, 14));
    m_react->setFixedSize(ReactButton);
    m_react->hide();
    for (QToolButton *button : {m_emote, m_react}) {
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::ArrowCursor);
        button->setProperty("opensEmotes", true);
    }
    auto *corner = new QHBoxLayout(m_input);
    corner->setContentsMargins(0, 0, 6, 0);
    corner->addWidget(m_emote, 0, Qt::AlignRight | Qt::AlignVCenter);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, 1, 1, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);
    layout->addWidget(m_join);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_error);
    layout->addWidget(m_input);

    connect(m_close, &QToolButton::clicked, this, &ChatWindow::closed);
    connect(m_minimize, &QToolButton::clicked, this, &ChatWindow::minimized);
    connect(m_menu, &QToolButton::clicked, this, &ChatWindow::showChatMenu);
    connect(m_view, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) { follow(url.toString()); });
    connect(m_view, &QWidget::customContextMenuRequested, this, &ChatWindow::showMenu);
    connect(m_emote, &QToolButton::clicked, this, [this]() { pickEmote(0); });
    connect(m_react, &QToolButton::clicked, this, [this]() { pickEmote(m_hovered); });
    connect(m_picker, &EmotePicker::chosen, this, [this](const QString &emote) {
        if (m_reactTo) react(m_reactTo, emote);
        else insertEmote(emote);
    });
    connect(m_input, &QTextEdit::textChanged, this, &ChatWindow::suggest);
    connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, m_react, &QWidget::hide);
    connect(m_join, &QPushButton::clicked, this, [this]() {
        if (const Friend *person = m_social->friendIn(m_chat)) emit joinRequested(person->address, person->title);
        else if (const Crew *crew = m_social->crewIn(m_chat)) emit joinRequested(crew->place, crew->placeTitle);
    });
    connect(qApp, &QApplication::applicationStateChanged, this, &ChatWindow::markSeen);
    refresh();
}

QString ChatWindow::title() const
{
    if (const Friend *person = m_social->friendIn(m_chat)) return person->name;
    if (const Crew *crew = m_social->crewIn(m_chat)) return crew->name;
    return {};
}

QPixmap ChatWindow::face() const
{
    const Friend *person = m_social->friendIn(m_chat);
    return person ? m_social->faceOf(person->id) : QPixmap();
}

void ChatWindow::refresh()
{
    const QString name = title();
    if (name.isEmpty()) return;
    m_name->setText(name);
    m_name->setToolTip(name);
    m_avatar->setPixmap(avatarOf(name, face(), devicePixelRatioF()));
    m_view->viewport()->update();
    m_menu->setToolTip(tr("Options"));
    m_minimize->setToolTip(tr("Minimize"));
    m_close->setToolTip(tr("Close"));
    m_input->setPlaceholderText(tr("Write a message"));
    m_emote->setIcon(Theme::icon(":/icons/emote.svg"));
    m_emote->setToolTip(tr("Emotes"));
    m_emote->setAccessibleName(m_emote->toolTip());
    m_react->setIcon(Theme::icon(":/icons/emote.svg"));
    m_react->setToolTip(tr("Add reaction"));
    m_react->setAccessibleName(m_react->toolTip());
    const Friend *person = m_social->friendIn(m_chat);
    const Crew *crew = m_social->crewIn(m_chat);
    const QString address = person ? person->address : crew->place;
    const QString place = person ? person->title : crew->placeTitle;
    const QString join = place.isEmpty() ? tr("Join the game") : tr("Join %1").arg(place);
    m_join->setText(m_join->fontMetrics().elidedText(join, Qt::ElideRight, Width - 32).replace('&', "&&"));
    m_join->setToolTip(join);
    m_join->setVisible(!address.isEmpty());
    fit();
    const qint64 revision = person ? person->revision : crew->revision;
    if (revision == m_revision) return;
    m_revision = revision;
    load();
}

void ChatWindow::blink(bool on)
{
    if (m_header->property("blink").toBool() == on) return;
    m_header->setProperty("blink", on);
    m_header->style()->unpolish(m_header);
    m_header->style()->polish(m_header);
}

void ChatWindow::write()
{
    m_input->setFocus();
}

bool ChatWindow::watched() const
{
    return isVisible() && window()->isActiveWindow();
}

void ChatWindow::showError(const QString &error)
{
    m_error->setText(error);
    m_error->setVisible(!error.isEmpty());
    fit();
}

void ChatWindow::setLimit(int height)
{
    if (height == m_limit) return;
    m_limit = height;
    fit();
}

void ChatWindow::fit()
{
    int extra = HeaderHeight + InputHeight + 1;
    if (!m_join->isHidden()) extra += m_join->sizeHint().height();
    if (!m_error->isHidden()) extra += m_error->heightForWidth(Width);
    int height = extra + std::clamp(int(std::ceil(m_view->document()->size().height())), MessagesMin, MessagesMax);
    if (m_limit > 0) height = std::min(height, m_limit);
    if (height == this->height()) return;
    const bool atEnd = m_view->verticalScrollBar()->maximum() - m_view->verticalScrollBar()->value() < NearEnd;
    setFixedHeight(height);
    emit resized();
    layout()->activate();
    if (m_picker->isVisible()) placePicker();
    if (atEnd) m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->maximum());
}

void ChatWindow::load(qint64 before)
{
    if (m_loading) {
        m_again = true;
        return;
    }
    m_loading = true;
    QJsonObject body{{"chat", m_chat}};
    if (before) body.insert("before", before);
    QPointer<ChatWindow> self(this);
    m_social->call("messages", body, [self, before](bool ok, const QJsonObject &page, const QString &error) {
        if (!self) return;
        self->m_loading = false;
        self->showError(error);
        if (ok) self->take(page, before != 0);
        if (std::exchange(self->m_again, false)) self->load();
    });
}

bool ChatWindow::isNew(const QJsonObject &message, qint64 after) const
{
    return idOf(message) > after && message.value("sender").toInteger() != m_social->id() && !message.value("removed").toBool();
}

void ChatWindow::take(const QJsonObject &page, bool older)
{
    QJsonArray front = older ? page.value("messages").toArray() : m_messages;
    const QJsonArray back = older ? m_messages : page.value("messages").toArray();
    const qint64 first = back.isEmpty() ? 0 : idOf(back.first());
    while (!front.isEmpty() && idOf(front.last()) >= first) front.removeLast();
    if (older || front.isEmpty()) m_more = page.value("more").toBool();
    for (const QJsonValue &message : back) front.append(message);
    m_messages = front;
    if (!older) {
        const qint64 seen = std::max(page.value("seen").toInteger(), m_seen);
        const bool fresh = std::any_of(m_messages.cbegin(), m_messages.cend(), [this, seen](const QJsonValue &message) { return isNew(message.toObject(), seen); });
        if (fresh && (!m_loaded || !watched()) && (m_newAfter < 0 || m_newAfter < m_seen)) {
            m_newAfter = seen;
            m_jump = true;
        }
        m_loaded = true;
    }
    render(older);
    markSeen();
}

QString ChatWindow::card(const QString &intro, const QString &content) const
{
    return "<span style=\"color:" + Theme::color("chat-muted") + ";\">" + intro + "</span></p><table width=\"100%\" cellpadding=\"6\" cellspacing=\"0\" bgcolor=\"" + Theme::color("chat-card") + "\"><tr><td>" + content + "</td></tr></table>";
}

QString ChatWindow::body(const QJsonObject &message) const
{
    const QString text = message.value("text").toString().toHtmlEscaped();
    const QString kind = message.value("kind").toString();
    const QString link = message.value("link").toString();
    const QString id = QString::number(idOf(message));
    if (message.value("removed").toBool()) return "<i style=\"color:" + Theme::color("chat-muted") + ";\">" + tr("Message deleted") + "</i>";
    if (kind == "join") {
        const QString address = GameServer::addressOf(link);
        if (address.isEmpty()) return "<i>" + tr("This invite does not work") + "</i>";
        const Place place = m_placeOf ? m_placeOf(address) : Place();
        QString content;
        if (const QImage picture = cropped(place.picture); !picture.isNull()) {
            m_view->document()->addResource(QTextDocument::ImageResource, QUrl("place:" + id), picture);
            content = "<img src=\"place:" + id + "\"><br>";
        }
        const QString host = Tunnel::isAddress(address) ? Tunnel::display(Tunnel::code(address)) : QUrl(address).host();
        content += "<b>" + (text.isEmpty() ? host.toHtmlEscaped() : text) + "</b>";
        if (place.players >= 0) content += "<br>" + tr("%n playing now", nullptr, place.players);
        return card(tr("invites you to play"), content + "<br><a href=\"join:" + id + "\">" + tr("Join") + "</a>");
    }
    if (kind == "share") {
        const auto request = Links::importOf(link);
        if (!request) return "<i>" + tr("This cannot be added") + "</i>";
        const QString what = request->kind == "map" ? tr("Map") : request->kind == "avatar" ? tr("Avatar") : request->kind == "item" ? tr("Item") : tr("Model");
        const QString label = request->kind == "map" ? tr("Add to my worlds") : request->kind == "avatar" ? tr("Add to my avatars") : tr("Add to my inventory");
        return card(tr("sends you something"), "<b>" + text + "</b><br>" + what + "<br><a href=\"import:" + id + "\">" + label + "</a>");
    }
    return Emotes::toHtml(text).replace('\n', "<br>");
}

QString ChatWindow::reactionsOf(const QJsonObject &message) const
{
    QString chips;
    for (const QJsonValue &value : message.value("reactions").toArray()) {
        const QJsonObject reaction = value.toObject();
        const QString emote = reaction.value("emote").toString();
        if (!Emotes::names().contains(emote)) continue;
        const QString key = QString::number(idOf(message)) + ":" + emote;
        m_view->document()->addResource(QTextDocument::ImageResource, QUrl("chip:" + key),
            chip(emote, int(reaction.value("names").toArray().size()), reaction.value("mine").toBool(), font(), devicePixelRatioF()));
        chips += "<a href=\"react:" + key + "\"><img src=\"chip:" + key + "\"></a> ";
    }
    return chips;
}

void ChatWindow::render(bool keepPlace)
{
    m_react->hide();
    QScrollBar *bar = m_view->verticalScrollBar();
    const int value = bar->value();
    const int fromEnd = bar->maximum() - value;
    const QString muted = Theme::color("chat-muted");
    QString html = "<style>a { color: " + Theme::color("chat-name") + "; font-weight: bold; text-decoration: none; } p { margin: 0; }</style>";
    if (m_more) html += "<p align=\"center\"><a href=\"older:\">" + tr("Show older messages") + "</a></p>";
    if (m_messages.isEmpty() && m_sending.isEmpty())
        html += "<p style=\"color:" + muted + ";\">" + tr("Say hi, or invite them to your game from the options above.") + "</p>";

    const QDate today = QDate::currentDate();
    QDateTime last;
    qint64 lastSender = -1;
    QString lastName;
    QList<Sender> senders;
    const QString indent = "margin-left:" + QString::number(FaceColumn) + "px;";
    bool parted = false;
    const auto add = [&](int index, qint64 sender, const QString &name, const QDateTime &sent, const QString &content, const QString &chips = {}) {
        const bool newDay = last.isValid() ? last.date() != sent.date() : sent.date() != today;
        if (newDay) {
            const QDate day = sent.date();
            const QString label = day == today ? tr("Today") : day == today.addDays(-1) ? tr("Yesterday")
                : timeText(sent, day.year() == today.year() ? "d MMMM" : "d MMMM yyyy");
            html += "<p align=\"center\" style=\"margin-top:12px;color:" + muted + ";font-size:11px;font-weight:bold;\">" + label + "</p>";
        }
        const auto mark = [index](qsizetype face) { return QStringLiteral("<a name=\"m%1.%2\">&#8203;</a>").arg(index).arg(face); };
        const bool part = !parted && m_newAfter >= 0 && index >= 0 && isNew(m_messages.at(index).toObject(), m_newAfter);
        if (part) {
            parted = true;
            html += "<p align=\"center\" style=\"margin-top:12px;color:" + Theme::color("chat-new") + ";font-size:11px;font-weight:bold;\"><a name=\"new\">&#8203;</a>" + tr("New messages") + "</p>";
        }
        const bool first = newDay || part || !last.isValid() || sender != lastSender || name != lastName || last.secsTo(sent) > GroupGap;
        if (first) {
            html += "<p style=\"" + indent + "margin-top:" + (part ? "6px" : last.isValid() || newDay ? "12px" : "0") + ";\">" + mark(senders.size())
                + "<span style=\"font-weight:bold;color:" + Theme::color(sender == m_social->id() ? "chat-mine" : "chat-name") + ";\">" + name.toHtmlEscaped()
                + "</span> <span style=\"color:" + muted + ";font-size:11px;\">&nbsp;" + timeText(sent, "HH:mm") + "</span></p>";
            senders.append({sender, name});
        }
        html += "<p style=\"" + indent + "margin-top:" + (first ? "0" : "3px") + ";\">" + mark(-1) + content;
        if (!content.endsWith("</table>")) html += "</p>";
        if (!chips.isEmpty()) html += "<p style=\"" + indent + "margin-top:4px;margin-bottom:2px;\">" + chips + "</p>";
        last = sent;
        lastSender = sender;
        lastName = name;
    };
    for (int i = 0; i < m_messages.size(); ++i) {
        const QJsonObject message = m_messages.at(i).toObject();
        const QString name = message.value("name").isString() ? message.value("name").toString() : tr("Deleted player");
        add(i, message.value("sender").toInteger(), name, QDateTime::fromSecsSinceEpoch(message.value("sent").toInteger()), body(message), reactionsOf(message));
    }
    for (const QString &text : std::as_const(m_sending))
        add(-1, m_social->id(), Settings::accountName(), QDateTime::currentDateTime(),
            "<span style=\"color:" + muted + ";\">" + Emotes::toHtml(text.toHtmlEscaped()).replace('\n', "<br>") + "</span>");
    static_cast<ChatView *>(m_view)->showHtml(html, senders);
    fit();
    const bool toEnd = !keepPlace && (fromEnd < NearEnd || !m_sending.isEmpty());
    bar->setValue(toEnd ? bar->maximum() : keepPlace ? std::max(0, bar->maximum() - fromEnd) : value);
    showNew();
}

void ChatWindow::showNew()
{
    const int top = static_cast<ChatView *>(m_view)->newTop();
    if (m_jump && top >= 0) m_view->verticalScrollBar()->setValue(top);
}

void ChatWindow::send()
{
    const QString text = m_input->text().trimmed();
    if (text.isEmpty()) return;
    if (text.size() > TextLimit) {
        showError(tr("A message can have up to %1 characters, this one has %2.").arg(TextLimit).arg(text.size()));
        return;
    }
    m_input->clear();
    showError({});
    m_newAfter = -1;
    m_sending.append(text);
    render();
    QPointer<ChatWindow> self(this);
    m_social->call("send", {{"chat", m_chat}, {"text", text}}, [self, text](bool ok, const QJsonObject &answer, const QString &error) {
        if (!self) return;
        self->m_sending.removeOne(text);
        if (!ok) {
            self->showError(error);
            const QString written = self->m_input->text();
            self->m_input->setPlainText(written.isEmpty() ? text : text + "\n" + written);
            self->m_input->moveCursor(QTextCursor::End);
            self->render();
            return;
        }
        const qint64 id = answer.value("id").toInteger();
        const bool known = std::any_of(self->m_messages.cbegin(), self->m_messages.cend(), [id](const QJsonValue &message) { return idOf(message) == id; });
        if (!known)
            self->m_messages.append(QJsonObject{{"id", id}, {"sender", self->m_social->id()}, {"name", Settings::accountName()}, {"kind", "text"},
                {"text", text}, {"sent", QDateTime::currentSecsSinceEpoch()}});
        self->render();
    });
}

void ChatWindow::suggest()
{
    static const QRegularExpression started("(?:^|[^a-z0-9:]):(?::|[a-z][a-z0-9_]*)$");
    const QTextCursor cursor = m_input->textCursor();
    const QRegularExpressionMatch match = started.match(cursor.block().text().left(cursor.positionInBlock()));
    if (!match.hasMatch()) {
        m_picker->hide();
        return;
    }
    m_reactTo = 0;
    m_suggesting = true;
    if (m_picker->open(match.captured().section(':', 1).remove(':'))) placePicker();
}

void ChatWindow::pickEmote(qint64 message)
{
    if (m_picker->isVisible() && m_reactTo == message && !m_suggesting) {
        m_picker->hide();
        return;
    }
    m_reactTo = message;
    m_suggesting = false;
    m_input->setFocus();
    m_picker->open({});
    placePicker();
}

void ChatWindow::placePicker()
{
    m_picker->setGeometry(1, m_input->y() - m_picker->height(), width() - 2, m_picker->height());
}

void ChatWindow::insertEmote(const QString &emote)
{
    QTextCursor cursor = m_input->textCursor();
    const QString before = cursor.block().text().left(cursor.positionInBlock());
    if (m_suggesting) {
        const qsizetype colon = before.endsWith("::") ? before.size() - 2 : before.lastIndexOf(':');
        cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, int(before.size() - colon));
    }
    const bool spaced = m_suggesting || before.isEmpty() || before.back().isSpace();
    cursor.insertText((spaced ? ":" : " :") + emote + ": ");
    m_input->setTextCursor(cursor);
    m_input->setFocus();
}

void ChatWindow::react(qint64 message, const QString &emote)
{
    for (int i = 0; i < m_messages.size(); ++i) {
        QJsonObject entry = m_messages.at(i).toObject();
        if (idOf(entry) != message) continue;
        QJsonArray reactions = entry.value("reactions").toArray();
        const QString me = Settings::accountName();
        int at = 0;
        while (at < reactions.size() && reactions.at(at).toObject().value("emote").toString() != emote) ++at;
        QJsonObject reaction = at < reactions.size() ? reactions.at(at).toObject() : QJsonObject{{"emote", emote}};
        const bool on = !reaction.value("mine").toBool();
        QJsonArray names = reaction.value("names").toArray();
        if (on) {
            names.append(me);
        } else {
            for (int n = int(names.size()) - 1; n >= 0; --n)
                if (names.at(n).toString() == me) names.removeAt(n);
        }
        reaction.insert("mine", on);
        reaction.insert("names", names);
        if (at == reactions.size()) reactions.append(reaction);
        else if (names.isEmpty()) reactions.removeAt(at);
        else reactions.replace(at, reaction);
        entry.insert("reactions", reactions);
        m_messages.replace(i, entry);
        render(true);
        QPointer<ChatWindow> self(this);
        m_social->call("react", {{"message", message}, {"emote", emote}, {"on", on}}, [self](bool ok, const QJsonObject &, const QString &error) {
            if (!self || ok) return;
            self->load();
            self->showError(error);
        });
        return;
    }
}

void ChatWindow::showReactButton(const QPoint &point)
{
    const auto *view = static_cast<ChatView *>(m_view);
    const int row = view->messageUnder(point);
    const QJsonObject message = row < 0 || row >= m_messages.size() ? QJsonObject() : m_messages.at(row).toObject();
    m_hovered = message.value("removed").toBool() ? 0 : idOf(message);
    if (!m_hovered) {
        m_react->hide();
        return;
    }
    m_react->move(m_view->viewport()->width() - m_react->width() - 6, std::max(2, view->rowOf(row).top()));
    m_react->show();
}

void ChatWindow::markSeen()
{
    if (!watched() || m_messages.isEmpty()) return;
    blink(false);
    m_jump = false;
    const Friend *person = m_social->friendIn(m_chat);
    const Crew *crew = m_social->crewIn(m_chat);
    const int unread = person ? person->unread : crew ? crew->unread : 0;
    const qint64 last = idOf(m_messages.last());
    if (last <= m_seen || unread == 0) return;
    m_seen = last;
    m_social->call("seen", {{"chat", m_chat}, {"message", last}});
}

void ChatWindow::follow(const QString &link)
{
    if (link == "older:") {
        if (!m_messages.isEmpty()) load(idOf(m_messages.first()));
        return;
    }
    const qint64 id = link.section(':', 1, 1).toLongLong();
    if (link.startsWith("react:")) {
        react(id, link.section(':', 2));
        return;
    }
    for (const QJsonValue &value : std::as_const(m_messages)) {
        if (idOf(value) != id) continue;
        const QJsonObject message = value.toObject();
        const QString target = message.value("link").toString();
        if (link.startsWith("join:")) {
            emit joinRequested(GameServer::addressOf(target), message.value("text").toString());
        } else if (const auto request = Links::importOf(target)) {
            emit importRequested(*request);
        }
        return;
    }
}

QJsonObject ChatWindow::messageAt(const QPoint &point) const
{
    const int found = m_view->cursorForPosition(point).block().userState();
    return found < 0 || found >= m_messages.size() ? QJsonObject() : m_messages.at(found).toObject();
}

void ChatWindow::report(qint64 message)
{
    QPointer<ChatWindow> self(this);
    bool ok = false;
    const QString reason = QInputDialog::getText(window(), tr("Report message"),
        tr("The message goes to the OpenKogama team. What is wrong with it?"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || !self) return;
    m_social->call("report", {{"message", message}, {"reason", reason.left(ReasonLimit)}}, [self](bool ok, const QJsonObject &, const QString &error) {
        if (self) self->showError(ok ? tr("Reported, thank you.") : error);
    });
}

void ChatWindow::showMenu(const QPoint &point)
{
    QMenu menu(this);
    if (m_view->textCursor().hasSelection()) Theme::decorate(menu.addAction(tr("Copy"), m_view, &QTextBrowser::copy), "copy");
    const QJsonObject message = messageAt(point);
    const qint64 id = message.value("id").toInteger();
    if (id && !message.value("removed").toBool()) {
        Theme::decorate(menu.addAction(tr("Add reaction"), this, [this, id]() { pickEmote(id); }), "emote");
        if (const QString text = message.value("text").toString(); !text.isEmpty())
            Theme::decorate(menu.addAction(tr("Copy message"), this, [text]() { QApplication::clipboard()->setText(text); }), "copy");
        if (message.value("sender").toInteger() == m_social->id())
            Theme::decorate(menu.addAction(tr("Delete message"), this, [this, id]() { m_social->call("delete", {{"message", id}}); }), "trash");
        else
            Theme::decorate(menu.addAction(tr("Report message..."), this, [this, id]() { report(id); }), "flag");
    }
    if (!menu.isEmpty()) menu.exec(m_view->viewport()->mapToGlobal(point));
}

void ChatWindow::showChatMenu()
{
    QMenu menu(this);
    if (const Friend *person = m_social->friendIn(m_chat)) m_friends->fillFriendMenu(&menu, person->id);
    else m_friends->fillCrewMenu(&menu, m_chat);
    menu.exec(m_menu->mapToGlobal(QPoint(0, m_menu->height())));
}

bool ChatWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_header && event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        emit minimized();
        return true;
    }
    if (watched == m_view->viewport() && event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        const QJsonObject message = messageAt(help->pos());
        if (const QString anchor = m_view->anchorAt(help->pos()); anchor.startsWith("react:")) {
            const QString emote = anchor.section(':', 2);
            QStringList names;
            for (const QJsonValue &value : message.value("reactions").toArray())
                if (value.toObject().value("emote").toString() == emote)
                    for (const QJsonValue &name : value.toObject().value("names").toArray()) names.append(name.toString(tr("Deleted player")));
            QToolTip::showText(help->globalPos(), ":" + emote + ": " + names.join(", "), m_view);
            return true;
        }
        if (message.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), timeText(QDateTime::fromSecsSinceEpoch(message.value("sent").toInteger()), "d MMMM yyyy, HH:mm"), m_view);
        return true;
    }
    if (watched == m_view->viewport() && event->type() == QEvent::MouseMove) showReactButton(static_cast<QMouseEvent *>(event)->position().toPoint());
    if (watched == m_view->viewport() && event->type() == QEvent::Leave) m_react->hide();
    if (watched == m_input && event->type() == QEvent::FocusIn) markSeen();
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (m_picker->isVisible() && key->key() == Qt::Key_Escape) {
            m_picker->hide();
            return true;
        }
        if (m_picker->isVisible() && m_suggesting) {
            switch (key->key()) {
            case Qt::Key_Return:
            case Qt::Key_Enter:
            case Qt::Key_Tab: m_picker->choose(); return true;
            case Qt::Key_Left: m_picker->step(-1); return true;
            case Qt::Key_Right: m_picker->step(1); return true;
            case Qt::Key_Up: m_picker->stepRow(-1); return true;
            case Qt::Key_Down: m_picker->stepRow(1); return true;
            default: break;
            }
        }
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && !(key->modifiers() & Qt::ShiftModifier)) {
            send();
            return true;
        }
        if (key->key() == Qt::Key_Escape) {
            emit minimized();
            return true;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void ChatWindow::changeEvent(QEvent *event)
{
    QFrame::changeEvent(event);
    if (event->type() != QEvent::LanguageChange && event->type() != QEvent::StyleChange && event->type() != QEvent::PaletteChange) return;
    if (!m_input || m_restyling) return;
    const QScopedValueRollback<bool> guard(m_restyling, true);
    refresh();
    render(true);
}

void ChatWindow::showEvent(QShowEvent *event)
{
    QFrame::showEvent(event);
    QTimer::singleShot(0, this, [this]() {
        render();
        m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->maximum());
        showNew();
        markSeen();
    });
}

void ChatWindow::hideEvent(QHideEvent *event)
{
    QFrame::hideEvent(event);
    if (!event->spontaneous() && m_newAfter < m_seen) m_newAfter = -1;
}
