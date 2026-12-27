#include "chatwindow.h"
#include "chatinput.h"
#include "chatview.h"
#include "dialogs.h"
#include "emotepicker.h"
#include "emotes.h"
#include "friendspanel.h"
#include "languages.h"
#include "links.h"
#include "personrow.h"
#include "settings.h"
#include "social.h"
#include "theme.h"
#include "tilegrid.h"
#include "tunnel.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStyle>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace {

constexpr int HeaderHeight = 49;
constexpr int IntroAvatar = 48;
constexpr int Side = 12;
constexpr int ToolSize = 22;
constexpr int InputHeight = 28;
constexpr int EmoteEdge = 2;
constexpr int KindSize = 32;
constexpr int CardPadding = 10;
constexpr int CardTop = 8;
constexpr int TextLimit = 1000;
constexpr int ReasonLimit = 300;
constexpr qint64 GroupGap = 7 * 60;
const QString Greeting = ":smile:";

qint64 idOf(const QJsonValue &message)
{
    return message.toObject().value("id").toInteger();
}

QPixmap avatarOf(const QList<QPixmap> &faces, const QString &status, int size, qreal ratio)
{
    const int edge = status.isEmpty() ? 0 : 2;
    QPixmap pixmap(QSize(size + edge, size + edge) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    paintAvatar(painter, QRect(0, 0, size, size), faces, status);
    return pixmap;
}

QString timeText(const QDateTime &time, const QString &format)
{
    return QLocale(Languages::current()).toString(time, format).toHtmlEscaped();
}

QString dateFormat(bool year)
{
    if (Languages::current().startsWith("es")) return year ? "d 'de' MMMM 'de' yyyy" : "d 'de' MMMM";
    return year ? "d MMMM yyyy" : "d MMMM";
}

QString colored(const QString &color, const QString &html)
{
    return "<span style=\"color:" + Theme::color(color) + ";\">" + html + "</span>";
}

QString table(int width, const QString &rows, const QString &color = {})
{
    return "<table width=\"" + QString::number(width) + "\" cellpadding=\"0\" cellspacing=\"0\"" + (color.isEmpty() ? QString() : " bgcolor=\"" + color + "\"") + ">" + rows + "</table>";
}

}

class CutLabel : public QLabel
{
public:
    CutLabel()
    {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

    void setFull(const QString &text)
    {
        m_full = text;
        cut();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        cut();
    }

private:
    void cut()
    {
        setText(fontMetrics().elidedText(m_full, Qt::ElideRight, width()));
        setToolTip(text() == m_full ? QString() : Qt::convertFromPlainText(m_full));
    }

    QString m_full;
};

ChatWindow::ChatWindow(qint64 chat, Social *social, FriendsPanel *friends, std::function<Place(const QString &)> placeOf, QWidget *parent)
    : QFrame(parent)
    , m_social(social)
    , m_friends(friends)
    , m_placeOf(std::move(placeOf))
    , m_chat(chat)
    , m_header(new QFrame)
    , m_avatar(new QLabel)
    , m_name(new CutLabel)
    , m_menu(new QToolButton)
    , m_close(new QToolButton)
    , m_line(new CutLabel)
    , m_join(new QToolButton)
    , m_view(new ChatView(social, Width - 2))
    , m_error(new QLabel)
    , m_emote(new QToolButton)
    , m_tools(new QFrame(m_view->viewport()))
    , m_react(new QToolButton)
    , m_options(new QToolButton)
    , m_picker(new EmotePicker(this))
    , m_input(new ChatInput(InputHeight))
{
    setObjectName("chatWindow");
    setFixedSize(Width, Height);
    m_header->setObjectName("chatHeader");
    m_header->setFixedHeight(HeaderHeight);
    m_name->setObjectName("chatName");
    m_line->setObjectName("chatLine");
    m_join->setObjectName("rowJoin");
    auto *names = new QVBoxLayout;
    names->setSpacing(0);
    names->addStretch();
    names->addWidget(m_name);
    names->addWidget(m_line);
    names->addStretch();
    auto *head = new QHBoxLayout(m_header);
    head->setContentsMargins(Side, 0, Side - (ToolSize - 12) / 2, 1);
    head->setSpacing(0);
    head->addWidget(m_avatar);
    head->addSpacing(8);
    head->addLayout(names, 1);
    head->addSpacing(4);
    head->addWidget(m_join);
    head->addSpacing(4);
    head->addWidget(m_menu);
    head->addWidget(m_close);

    m_view->viewport()->installEventFilter(this);
    m_error->setObjectName("chatError");
    m_error->setTextFormat(Qt::PlainText);
    m_error->setWordWrap(true);
    m_error->setContentsMargins(Side, 6, Side, 0);
    m_error->hide();
    m_input->setObjectName("chatInput");
    m_input->setTabChangesFocus(true);
    m_input->installEventFilter(this);

    m_tools->setObjectName("chatTools");
    auto *tools = new QHBoxLayout(m_tools);
    tools->setContentsMargins(1, 1, 1, 1);
    tools->setSpacing(0);
    tools->addWidget(m_react);
    tools->addWidget(m_options);
    m_tools->hide();
    for (QToolButton *button : {m_menu, m_close, m_react, m_options, m_emote}) {
        button->setObjectName("chatTool");
        button->setAutoRaise(true);
        button->setIconSize(QSize(16, 16));
        button->setFixedSize(ToolSize, ToolSize);
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::ArrowCursor);
    }
    m_join->setAutoRaise(true);
    m_join->setProperty("plain", true);
    m_join->setFixedSize(ToolSize, ToolSize);
    m_join->setFocusPolicy(Qt::NoFocus);
    for (QToolButton *button : {m_join, m_close}) button->setIconSize(QSize(12, 12));
    for (QToolButton *button : {m_menu, m_options}) button->setText(QString::fromUtf8("\u2022\u2022\u2022"));
    for (QToolButton *button : {m_react, m_emote}) button->setProperty("opensEmotes", true);
    auto *corner = new QHBoxLayout(m_input);
    corner->setContentsMargins(0, 0, EmoteEdge, EmoteEdge);
    m_input->verticalScrollBar()->installEventFilter(this);
    corner->addWidget(m_emote, 0, Qt::AlignRight | Qt::AlignBottom);

    auto *foot = new QHBoxLayout;
    foot->setContentsMargins(Side, 6, Side, Side);
    foot->addWidget(m_input);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_error);
    layout->addLayout(foot);

    connect(m_close, &QToolButton::clicked, this, &ChatWindow::closed);
    connect(m_menu, &QToolButton::clicked, this, &ChatWindow::showChatMenu);
    connect(m_view, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) { follow(url.toString()); });
    connect(m_view, &QWidget::customContextMenuRequested, this, &ChatWindow::showMenu);
    connect(m_emote, &QToolButton::clicked, this, [this]() { pickEmote(0); });
    connect(m_react, &QToolButton::clicked, this, [this]() { pickEmote(m_hovered); });
    connect(m_options, &QToolButton::clicked, this, [this]() {
        QMenu menu(window());
        fillMessageMenu(&menu, messageOf(m_hovered));
        if (!menu.isEmpty()) menu.exec(m_options->mapToGlobal(QPoint(0, m_options->height())));
    });
    connect(m_picker, &EmotePicker::chosen, this, [this](const QString &emote) {
        if (m_reactTo) react(m_reactTo, emote);
        else insertEmote(emote);
    });
    connect(m_input, &QTextEdit::textChanged, this, &ChatWindow::suggest);
    connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        m_tools->hide();
        if (value == 0) loadOlder();
    });
    connect(m_join, &QToolButton::clicked, this, [this]() {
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

QList<QPixmap> ChatWindow::faces() const
{
    if (const Friend *person = m_social->friendIn(m_chat)) return {m_social->faceOf(person->id)};
    if (const Crew *crew = m_social->crewIn(m_chat)) return m_social->facesOf(*crew);
    return {};
}

void ChatWindow::refresh()
{
    const QString name = title();
    if (name.isEmpty()) return;
    const Friend *person = m_social->friendIn(m_chat);
    const Crew *crew = m_social->crewIn(m_chat);
    m_name->setFull(name);
    m_avatar->setPixmap(avatarOf(faces(), person ? person->status : QString(), ChatView::FaceSize, devicePixelRatioF()));
    m_view->viewport()->update();
    drawIcons();
    m_menu->setToolTip(tr("Options"));
    m_close->setToolTip(tr("Close"));
    m_input->setPlaceholderText(m_input->fontMetrics().elidedText(tr("Message %1").arg(name), Qt::ElideRight, Width - Side * 2 - InputHeight - CardPadding * 2));
    m_emote->setToolTip(tr("Emotes"));
    m_react->setToolTip(tr("Add reaction"));
    m_options->setToolTip(tr("Options"));
    m_join->setToolTip(tr("Join"));
    for (QToolButton *button : {m_menu, m_close, m_react, m_options, m_emote, m_join}) button->setAccessibleName(button->toolTip());

    const QString line = person ? FriendsPanel::lineOf(*person) : FriendsPanel::lineOf(*crew);
    m_line->setFull(line);
    m_line->setVisible(!line.isEmpty());
    m_join->setVisible(!(person ? person->address : crew->place).isEmpty());
    const qint64 revision = person ? person->revision : crew->revision;
    if (revision == m_revision) return;
    m_revision = revision;
    load();
}

void ChatWindow::redraw()
{
    const bool invited = std::any_of(m_messages.cbegin(), m_messages.cend(), [](const QJsonValue &message) { return message.toObject().value("kind").toString() == "join"; });
    if (m_loaded && invited && !m_view->textCursor().hasSelection()) render(true);
}

void ChatWindow::drawIcons()
{
    m_join->setIcon(joinIcon(true, 12, devicePixelRatioF()));
    m_close->setIcon(Theme::toolIcon(":/close.svg", 12));
    for (QToolButton *button : {m_react, m_emote}) button->setIcon(Theme::toolIcon("emote", 16));
}

void ChatWindow::blink(bool on)
{
    if (m_header->property("blink").toBool() == on) return;
    m_header->setProperty("blink", on);
    for (QWidget *part : QList<QWidget *>{m_header, m_name, m_line, m_menu}) {
        part->style()->unpolish(part);
        part->style()->polish(part);
    }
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
}

void ChatWindow::setLimit(int height)
{
    setFixedHeight(std::min(Height, height));
}

void ChatWindow::loadOlder()
{
    if (m_more && !m_loading && !m_rendering && isVisible()) load(idOf(m_messages.first()));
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
    if (m_view->verticalScrollBar()->maximum() == 0) loadOlder();
}

QString ChatWindow::intro() const
{
    m_view->setPicture("intro:", avatarOf(faces(), {}, IntroAvatar, devicePixelRatioF()));
    QString html = "<p><img src=\"intro:\"></p><p style=\"margin-top:6px;\"><b>" + title().toHtmlEscaped() + "</b></p>";
    if (m_messages.isEmpty() && m_sending.isEmpty())
        html += "<p>" + colored("muted", tr("No messages yet")) + "</p><p style=\"margin-top:8px;\">" + m_view->buttonTo("hi:", tr("Say hi"), false) + "</p>";
    return html;
}

QString ChatWindow::inviteCard(const QString &name, const QString &address, const QString &id, bool mine) const
{
    const Place place = m_placeOf ? m_placeOf(address) : Place();
    const int width = m_view->textWidth();
    const qreal ratio = devicePixelRatioF();
    const QString side = QString::number(CardPadding) + "px";
    const QSize button = m_view->buttonSize(tr("Join"), true);
    const int room = mine ? width - CardPadding : width - button.width() - CardPadding * 2;
    QString rows;
    if (QPixmap picture; picture.loadFromData(place.picture)) {
        picture = TileGrid::cover(picture, QSize(width, width * TileGrid::ShareImage.height() / TileGrid::ShareImage.width()) * ratio);
        picture.setDevicePixelRatio(ratio);
        m_view->setPicture("place:" + id, picture);
        rows = "<tr><td><img src=\"place:" + id + "\"></td></tr>";
    }
    QFont bold = font();
    bold.setBold(true);
    QString words = "<p><b>" + QFontMetrics(bold).elidedText(name, Qt::ElideRight, room - CardPadding).toHtmlEscaped() + "</b></p>";
    if (place.players >= 0) words += "<p>" + colored("muted", tr("%n player(s)", nullptr, place.players)) + "</p>";
    words = " style=\"padding:" + QString::number(CardTop) + "px 0 " + QString::number(CardTop) + "px " + side + ";\">" + words + "</td>";
    if (mine) {
        rows += "<tr><td" + words + "</tr>";
    } else {
        const int above = CardTop + (fontMetrics().height() * (place.players >= 0 ? 2 : 1) - button.height()) / 2;
        rows += "<tr><td>" + table(width, "<tr><td width=\"" + QString::number(room) + "\"" + words + "<td align=\"right\" style=\"padding:" + QString::number(above)
            + "px " + side + " 0 0;\">" + m_view->buttonTo("join:" + id, tr("Join"), true) + "</td></tr>") + "</td></tr>";
    }
    return table(width + ChatView::Indent, rows, Theme::color("field"));
}

QString ChatWindow::shareCard(const QString &name, const ImportRequest &request, const QString &id, bool mine) const
{
    const bool map = request.kind == "map", avatar = request.kind == "avatar";
    const qreal ratio = devicePixelRatioF();
    const int width = m_view->textWidth();
    const QString side = QString::number(CardPadding) + "px";
    QPixmap tile(QSize(KindSize, KindSize) * ratio);
    tile.setDevicePixelRatio(ratio);
    tile.fill(QColor(Theme::color("button")));
    QPainter painter(&tile);
    painter.drawPixmap((KindSize - 16) / 2, (KindSize - 16) / 2, Theme::glyph(map ? "globe" : avatar ? "user" : "cube", QColor(Theme::color("text")), 16, ratio));
    painter.end();
    m_view->setPicture("kind:" + request.kind, tile);
    QFont bold = font();
    bold.setBold(true);
    const QString what = map ? tr("Map") : avatar ? tr("Avatar") : request.kind == "item" ? tr("Item") : tr("Model");
    QString rows = "<tr><td>" + table(width, "<tr><td width=\"" + QString::number(KindSize + CardPadding * 2) + "\" style=\"padding:" + side + ";\"><img src=\"kind:" + request.kind
        + "\"></td><td valign=\"middle\"><p><b>" + QFontMetrics(bold).elidedText(name, Qt::ElideRight, width - KindSize - CardPadding * 3).toHtmlEscaped() + "</b></p><p>"
        + colored("muted", what) + "</p></td></tr>") + "</td></tr>";
    if (!mine)
        rows += "<tr><td style=\"padding:0 " + side + " " + side + " " + side + ";\">"
            + m_view->buttonTo("import:" + id, map ? tr("Add to my worlds") : avatar ? tr("Add to my avatars") : tr("Add to my inventory"), false) + "</td></tr>";
    return table(width + ChatView::Indent, rows, Theme::color("field"));
}

QString ChatWindow::cardOf(const QJsonObject &message) const
{
    const QString kind = message.value("kind").toString();
    const QString link = message.value("link").toString();
    const QString text = message.value("text").toString().simplified();
    const QString id = QString::number(idOf(message));
    const bool mine = message.value("sender").toInteger() == m_social->id();
    if (message.value("removed").toBool()) return {};
    if (kind == "join") {
        const QString address = GameServer::addressOf(link);
        if (address.isEmpty()) return {};
        const QString host = Tunnel::isAddress(address) ? Tunnel::display(Tunnel::code(address)) : QUrl(address).host();
        return inviteCard(text.isEmpty() ? host : text, address, id, mine);
    }
    if (kind != "share") return {};
    const auto request = Links::importOf(link);
    return request ? shareCard(text, *request, id, mine) : QString();
}

QString ChatWindow::textOf(const QJsonObject &message) const
{
    const QString kind = message.value("kind").toString();
    if (message.value("removed").toBool()) return colored("muted", tr("Message deleted"));
    if (kind == "join") return colored("muted", tr("This invite does not work"));
    if (kind == "share") return colored("muted", tr("This cannot be added"));
    return Emotes::toHtml(message.value("text").toString().toHtmlEscaped()).replace('\n', "<br>");
}

QString ChatWindow::reactionsOf(const QJsonObject &message) const
{
    QString chips;
    for (const QJsonValue &value : message.value("reactions").toArray()) {
        const QJsonObject reaction = value.toObject();
        const QString emote = reaction.value("emote").toString();
        if (!Emotes::names().contains(emote)) continue;
        chips += m_view->chipTo("react:" + QString::number(idOf(message)) + ":" + emote, emote,
            int(reaction.value("names").toArray().size()), reaction.value("mine").toBool());
    }
    return chips;
}

void ChatWindow::render(bool keepPlace)
{
    const QScopedValueRollback<bool> guard(m_rendering, true);
    m_tools->hide();
    QScrollBar *bar = m_view->verticalScrollBar();
    const int value = bar->value();
    const int fromEnd = bar->maximum() - value;
    const bool toEnd = !keepPlace && (m_view->atEnd() || !m_sending.isEmpty());
    const QString indent = "margin-left:" + QString::number(ChatView::Indent) + "px;";
    QString html = "<style>a { text-decoration: none; } p { margin: 0; }</style>";
    if (m_loaded && !m_more) html += intro();

    const QDate today = QDate::currentDate();
    QDateTime last, started;
    qint64 lastSender = -1;
    QString lastName;
    QList<ChatView::Row> rows;
    bool parted = false;
    const auto add = [&](qint64 sender, const QString &name, const QDateTime &sent, bool fresh, const QString &text, const QString &card = {}, const QString &chips = {}) {
        const bool newDay = last.isValid() ? last.date() != sent.date() : sent.date() != today;
        const bool part = fresh && !parted;
        parted |= part;
        if (newDay || part) {
            const QDate day = sent.date();
            const QString date = !newDay ? QString() : day == today ? tr("Today") : day == today.addDays(-1) ? tr("Yesterday")
                : timeText(sent, day.year() == today.year() ? dateFormat(false) : "d MMM yyyy");
            const QString label = !part ? date : "<b>" + (date.isEmpty() ? QString() : date + " &middot; ") + tr("New") + "</b>";
            html += "<p align=\"center\" style=\"margin-top:12px;color:" + Theme::color(part ? "fresh" : "muted")
                + ";\"><a name=\"" + (part ? "day.new" : "day") + "\">&nbsp;</a>" + label + "</p>";
        }
        const bool first = newDay || part || !last.isValid() || sender != lastSender || name != lastName || started.secsTo(sent) > GroupGap;
        if (first) started = sent;
        const QString mark = "<a name=\"row." + QString::number(rows.size()) + "\">&nbsp;</a>";
        if (first)
            html += "<p style=\"" + indent + "margin-top:" + (part || newDay ? "8px" : html.contains("<p") ? "14px" : "0") + ";\">" + mark
                + "<b>" + name.toHtmlEscaped() + "</b>" + colored("muted", "&nbsp;&nbsp;" + timeText(sent, "HH:mm")) + "</p>";
        if (card.isEmpty()) html += "<p style=\"" + indent + "margin-top:" + (first ? "1px" : "4px") + ";\">" + mark + text + "</p>";
        else html += (first ? QString() : "<p style=\"" + indent + "\">" + mark + "</p>") + card;
        if (!chips.isEmpty()) html += "<p style=\"" + indent + "margin-top:4px;\">" + chips + "</p>";
        rows.append({sender, timeText(sent, "HH:mm"), first});
        last = sent;
        lastSender = sender;
        lastName = name;
    };
    for (const QJsonValue &value : std::as_const(m_messages)) {
        const QJsonObject message = value.toObject();
        const QString name = message.value("name").isString() ? message.value("name").toString() : tr("Deleted player");
        add(message.value("sender").toInteger(), name, QDateTime::fromSecsSinceEpoch(message.value("sent").toInteger()),
            m_newAfter >= 0 && isNew(message, m_newAfter), textOf(message), cardOf(message), reactionsOf(message));
    }
    for (const QString &text : std::as_const(m_sending))
        add(m_social->id(), Settings::accountName(), QDateTime::currentDateTime(), false, colored("muted", Emotes::toHtml(text.toHtmlEscaped()).replace('\n', "<br>")));
    m_view->showHtml(html, rows);
    bar->setValue(toEnd ? bar->maximum() : keepPlace ? std::max(0, bar->maximum() - fromEnd) : value);
    showNew();
}

void ChatWindow::showNew()
{
    const int top = m_view->newTop();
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
    post(text);
}

void ChatWindow::post(const QString &text)
{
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
    m_picker->setGeometry(m_input->x(), m_input->y() - m_picker->height() - 6, m_input->width(), m_picker->height());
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

void ChatWindow::showTools(const QPoint &point)
{
    const int row = m_view->rowUnder(point);
    const QJsonObject message = row < 0 || row >= m_messages.size() ? QJsonObject() : m_messages.at(row).toObject();
    m_hovered = message.value("removed").toBool() ? 0 : idOf(message);
    m_tools->setVisible(m_hovered);
    if (m_hovered) m_tools->move(m_view->viewport()->width() - m_tools->sizeHint().width() - Side, std::max(2, m_view->rowOf(row).top() - ToolSize / 2));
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
    if (link == "hi:") {
        post(Greeting);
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

QJsonObject ChatWindow::messageOf(qint64 id) const
{
    for (const QJsonValue &message : m_messages)
        if (idOf(message) == id) return message.toObject();
    return {};
}

QJsonObject ChatWindow::messageAt(const QPoint &point) const
{
    const int row = m_view->rowUnder(point);
    return row < 0 || row >= m_messages.size() ? QJsonObject() : m_messages.at(row).toObject();
}

void ChatWindow::report(qint64 message)
{
    QPointer<ChatWindow> self(this);
    const auto reason = Dialogs::text(window(), tr("Report message"), tr("The message goes to the OpenKogama team. What is wrong with it?"),
        tr("Report"), ReasonLimit, {}, false);
    if (!reason || !self) return;
    m_social->call("report", {{"message", message}, {"reason", *reason}}, [self](bool ok, const QJsonObject &, const QString &error) {
        if (self) self->showError(ok ? tr("Reported, thank you.") : error);
    });
}

void ChatWindow::fillMessageMenu(QMenu *menu, const QJsonObject &message)
{
    const qint64 id = idOf(message);
    if (!id || message.value("removed").toBool()) return;
    Theme::decorate(menu->addAction(tr("Add reaction"), this, [this, id]() { pickEmote(id); }), "emote");
    if (const QString text = message.value("text").toString(); !text.isEmpty())
        Theme::decorate(menu->addAction(tr("Copy message"), this, [text]() { QApplication::clipboard()->setText(text); }), "copy");
    if (message.value("sender").toInteger() == m_social->id())
        Theme::decorate(menu->addAction(tr("Delete message"), this, [this, id]() { m_social->call("delete", {{"message", id}}); }), "trash");
    else
        Theme::decorate(menu->addAction(tr("Report message..."), this, [this, id]() { report(id); }), "flag");
}

void ChatWindow::showMenu(const QPoint &point)
{
    QMenu menu(window());
    if (m_view->textCursor().hasSelection()) Theme::decorate(menu.addAction(tr("Copy"), m_view, &QTextBrowser::copy), "copy");
    fillMessageMenu(&menu, messageAt(point));
    if (!menu.isEmpty()) menu.exec(m_view->viewport()->mapToGlobal(point));
}

void ChatWindow::showChatMenu()
{
    QMenu menu(window());
    if (const Friend *person = m_social->friendIn(m_chat)) m_friends->fillFriendMenu(&menu, person->id, true);
    else m_friends->fillCrewMenu(&menu, m_chat);
    menu.exec(m_menu->mapToGlobal(QPoint(0, m_menu->height())));
}

bool ChatWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view->viewport() && event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        const QJsonObject message = messageAt(help->pos());
        if (const QString anchor = m_view->anchorAt(help->pos()); anchor.startsWith("react:")) {
            const QString emote = anchor.section(':', 2);
            QStringList names;
            for (const QJsonValue &value : message.value("reactions").toArray())
                if (value.toObject().value("emote").toString() == emote)
                    for (const QJsonValue &name : value.toObject().value("names").toArray()) names.append(name.toString(tr("Deleted player")));
            QToolTip::showText(help->globalPos(), Qt::convertFromPlainText(":" + emote + ": " + names.join(", ")), m_view);
            return true;
        }
        if (message.isEmpty() || !m_view->overTime(help->pos())) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), timeText(QDateTime::fromSecsSinceEpoch(message.value("sent").toInteger()), dateFormat(true) + ", HH:mm"), m_view);
        return true;
    }
    if (watched == m_view->viewport() && event->type() == QEvent::MouseMove) showTools(static_cast<QMouseEvent *>(event)->position().toPoint());
    if (watched == m_view->viewport() && event->type() == QEvent::Leave) m_tools->hide();
    if (watched == m_input->verticalScrollBar() && (event->type() == QEvent::Show || event->type() == QEvent::Hide))
        m_input->layout()->setContentsMargins(0, 0, EmoteEdge + (event->type() == QEvent::Show ? m_input->verticalScrollBar()->sizeHint().width() : 0), EmoteEdge);
    if (watched == m_input && event->type() == QEvent::Resize && m_picker->isVisible()) QTimer::singleShot(0, this, &ChatWindow::placePicker);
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
            emit closed();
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
        m_view->toEnd();
        showNew();
        markSeen();
    });
}

void ChatWindow::hideEvent(QHideEvent *event)
{
    QFrame::hideEvent(event);
    if (!event->spontaneous() && m_newAfter < m_seen) m_newAfter = -1;
}
