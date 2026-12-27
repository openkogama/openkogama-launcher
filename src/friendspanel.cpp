#include "friendspanel.h"
#include "account.h"
#include "dialogs.h"
#include "personrow.h"
#include "settings.h"
#include "social.h"
#include "theme.h"
#include "tunnel.h"

#include <QApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabBar>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace {

constexpr int NameLimit = 20;
constexpr int CrewNameLimit = 30;
constexpr int HeadTop = 8;
constexpr int ToolSize = 22;
constexpr int ToolIcon = 12;
constexpr int Side = 12;
constexpr int StartGap = 10;

QIcon statusIcon(const QString &status)
{
    constexpr int Size = 16;
    const qreal ratio = qApp->devicePixelRatio();
    QPixmap pixmap(QSize(Size, Size) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    paintStatus(painter, QRectF(3, 3, Size - 6, Size - 6), status);
    return QIcon(pixmap);
}

QString placeName(const QString &title, const QString &address)
{
    if (!title.isEmpty()) return title;
    return Tunnel::isAddress(address) ? Tunnel::display(Tunnel::code(address)) : QUrl(address).host();
}

QString menuText(QString text)
{
    return text.replace('&', "&&");
}

bool holds(const Crew &crew, qint64 id)
{
    return std::any_of(crew.members.cbegin(), crew.members.cend(), [id](const Person &member) { return member.id == id; });
}

}

FriendsPanel::FriendsPanel(Social *social, QWidget *parent)
    : QWidget(parent)
    , m_social(social)
    , m_menu(new QMenu(this))
    , m_bar(new QWidget)
    , m_me(new QVBoxLayout(m_bar))
    , m_head(new QHBoxLayout)
    , m_title(new QTabBar)
    , m_add(new QToolButton)
    , m_fold(new QToolButton)
    , m_scroll(new QScrollArea)
    , m_list(new QWidget)
    , m_rows(new QVBoxLayout(m_list))
    , m_start(new QWidget)
    , m_note(new QLabel)
    , m_signIn(new QPushButton)
{
    setObjectName("friendsPanel");
    setAttribute(Qt::WA_StyledBackground);
    m_menu->setObjectName("statusMenu");
    m_bar->setObjectName("friendsMeBar");
    m_bar->setAttribute(Qt::WA_StyledBackground);
    m_bar->setFixedHeight(BarHeight);
    m_me->setContentsMargins(0, 1, 0, 0);
    m_me->setAlignment(Qt::AlignTop);
    m_title->setDrawBase(false);
    m_title->setExpanding(false);
    m_title->setUsesScrollButtons(false);
    m_title->setFocusPolicy(Qt::NoFocus);
    m_title->addTab(QString());
    Theme::decorate(m_title, {"users"}, false);
    m_add->setPopupMode(QToolButton::InstantPopup);
    m_add->setMenu(new QMenu(m_add));
    connect(m_add->menu(), &QMenu::aboutToShow, this, [this]() {
        m_add->menu()->clear();
        Theme::decorate(m_add->menu()->addAction(tr("Add a friend..."), this, &FriendsPanel::addFriend), "user-plus");
        QAction *crew = m_add->menu()->addAction(tr("New crew..."), this, &FriendsPanel::newCrew);
        crew->setEnabled(!m_social->friends().isEmpty());
        Theme::decorate(crew, "users");
    });
    connect(m_fold, &QToolButton::clicked, this, &FriendsPanel::foldRequested);
    for (QToolButton *button : {m_add, m_fold}) {
        button->setObjectName("friendsTool");
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setIconSize(QSize(ToolIcon, ToolIcon));
        button->setFixedSize(ToolSize, ToolSize);
    }
    m_head->setSpacing(0);
    m_head->addWidget(m_title);
    m_head->addStretch();
    m_head->addWidget(m_add);
    m_head->addWidget(m_fold);

    m_note->setObjectName("friendsNote");
    m_signIn->setObjectName("rowWord");
    m_note->setWordWrap(true);
    m_note->setTextFormat(Qt::PlainText);
    auto *start = new QVBoxLayout(m_start);
    start->setContentsMargins(Side, 0, Side, StartGap);
    start->setSpacing(10);
    start->addWidget(m_note);
    start->addWidget(m_signIn, 0, Qt::AlignLeft);
    connect(m_signIn, &QPushButton::clicked, this, [this]() {
        if (Account::name().isEmpty()) QDesktopServices::openUrl(Account::signInPage());
        else addFriend();
    });

    m_rows->setContentsMargins(0, 0, 0, 8);
    m_rows->setSpacing(0);
    m_list->setObjectName("friendsList");
    m_scroll->setObjectName("friendsScroll");
    m_scroll->setWidget(m_list);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    m_list->setAutoFillBackground(false);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, HeadTop, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(m_head);
    layout->addSpacing(HeadTop);
    layout->addWidget(m_start);
    layout->addWidget(m_scroll, 1);
    layout->addWidget(m_bar);

    m_later.setSingleShot(true);
    m_later.setInterval(100);
    connect(&m_later, &QTimer::timeout, this, &FriendsPanel::rebuild);
    connect(m_social, &Social::changed, this, &FriendsPanel::rebuild);
    rebuild();
}

void FriendsPanel::setNarrow(bool narrow, bool foldable)
{
    if (narrow == m_narrow && foldable == m_foldable) return;
    m_narrow = narrow;
    m_foldable = foldable;
    m_scroll->setVerticalScrollBarPolicy(narrow ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    rebuild();
}

void FriendsPanel::setOpenChats(const QList<qint64> &chats)
{
    m_openChats = chats;
    for (auto row = m_chatRows.cbegin(); row != m_chatRows.cend(); ++row) row.value()->setOpen(chats.contains(row.key()));
}

void FriendsPanel::setPlaces(const QList<Place> &places)
{
    if (places == m_places) return;
    m_places = places;
    if (needsPlaces()) rebuildSoon();
}

bool FriendsPanel::read(qint64 chat) const
{
    return m_openChats.contains(chat) && window()->isActiveWindow();
}

bool FriendsPanel::needsPlaces() const
{
    const QList<Friend> &friends = m_social->friends();
    return !m_narrow && std::none_of(friends.cbegin(), friends.cend(), [](const Friend &person) { return person.online(); });
}

QString FriendsPanel::lineOf(const Friend &person)
{
    if (!person.address.isEmpty()) return placeName(person.title, person.address);
    if (person.kind.isEmpty()) return {};
    return person.kind == "build" ? tr("Building") : person.kind == "avatar" ? tr("Editing an avatar") : tr("Playing");
}

QString FriendsPanel::lineOf(const Crew &crew)
{
    return crew.place.isEmpty() ? tr("%n player(s)", nullptr, int(crew.members.size())) : placeName(crew.placeTitle, crew.place);
}

void FriendsPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) rebuild();
    if (event->type() == QEvent::StyleChange) QTimer::singleShot(0, this, &FriendsPanel::rebuild);
}

void FriendsPanel::addGroup(const QString &name, int count)
{
    if (!m_narrow) {
        auto *title = new QLabel(QStringLiteral("%1 \u00b7 %2").arg(name).arg(count));
        title->setObjectName(m_rows->count() == 0 ? "friendsFirstGroup" : "friendsGroup");
        title->setTextFormat(Qt::PlainText);
        title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        title->setIndent(0);
        m_rows->addWidget(title);
        return;
    }
    if (m_rows->count() == 0) return;
    auto *line = new QFrame;
    line->setObjectName("friendsGroupLine");
    line->setFixedSize(PersonRow::AvatarSize, 1);
    m_rows->addSpacing(6);
    m_rows->addWidget(line, 0, Qt::AlignHCenter);
    m_rows->addSpacing(6);
}

void FriendsPanel::rebuild()
{
    if (QApplication::mouseButtons() && (m_list->underMouse() || m_bar->underMouse())) {
        m_later.start();
        return;
    }
    const int scrolled = m_scroll->verticalScrollBar()->value();
    setUpdatesEnabled(false);
    fill();
    for (QLayout *rows : {static_cast<QLayout *>(m_me), static_cast<QLayout *>(m_rows)}) {
        for (int i = 0; i < rows->count(); ++i)
            if (QWidget *row = rows->itemAt(i)->widget()) row->show();
    }
    layout()->activate();
    m_rows->activate();
    QCoreApplication::sendPostedEvents(m_scroll->viewport(), QEvent::LayoutRequest);
    m_scroll->verticalScrollBar()->setValue(scrolled);
    setUpdatesEnabled(true);
}

void FriendsPanel::fill()
{
    const bool signedIn = !Account::name().isEmpty();
    const bool connected = m_social->connected();
    const QString status = m_social->status();
    while (QLayoutItem *item = m_me->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    m_bar->setVisible(signedIn);
    if (signedIn) {
        auto *me = new PersonRow(Account::name());
        const auto show = [this, me]() {
            fillMenu();
            m_menu->popup(me->mapToGlobal(QPoint(0, -m_menu->sizeHint().height())));
        };
        me->setObjectName("friendsMe");
        me->setFaces({m_social->faceOf(m_social->id())});
        me->setStatus(connected ? status : QStringLiteral("invisible"));
        me->setLine(!connected ? tr("Connecting...") : status == "away" ? tr("Away") : status == "invisible" ? tr("Invisible") : tr("Online"));
        me->setActions({{":/settings.svg", tr("Your status and picture"), show}});
        me->setNarrow(m_narrow);
        me->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(me, &PersonRow::clicked, this, show);
        connect(me, &QWidget::customContextMenuRequested, this, show);
        m_me->addWidget(me);
    }
    m_title->setTabText(0, tr("Friends"));
    m_title->setVisible(!m_narrow);
    const int edge = m_narrow ? (Narrow - ToolSize) / 2 : Side - (ToolSize - ToolIcon) / 2;
    const int above = m_narrow ? (m_title->sizeHint().height() - ToolSize) / 2 : 0;
    m_head->setContentsMargins(m_narrow ? edge - 1 : Side, above, edge, above);
    m_add->setIcon(Theme::toolIcon(":/plus.svg", ToolIcon));
    m_add->setToolTip(tr("Add a friend or start a crew"));
    m_add->setAccessibleName(m_add->toolTip());
    m_add->setVisible(signedIn && connected && !(m_narrow && m_foldable));
    m_fold->setIcon(Theme::toolIcon(m_narrow ? ":/arrow-left.svg" : ":/arrow-right.svg", ToolIcon));
    m_fold->setToolTip(m_narrow ? tr("Expand") : tr("Collapse"));
    m_fold->setAccessibleName(m_fold->toolTip());
    m_fold->setVisible(m_foldable);

    const bool alone = signedIn && connected && m_social->friends().isEmpty() && m_social->requests().isEmpty()
        && m_social->hints().isEmpty() && m_social->crews().isEmpty();
    m_note->setText(signedIn ? tr("No friends yet") : tr("Sign in to play and chat with friends."));
    m_signIn->setText(signedIn ? tr("Add a friend...") : tr("Sign in"));
    m_start->setVisible((!signedIn || alone) && !m_narrow);

    m_chatRows.clear();
    while (QLayoutItem *item = m_rows->takeAt(0)) {
        if (QWidget *row = item->widget()) {
            row->hide();
            row->deleteLater();
        }
        delete item;
    }
    const auto joinTo = [this](PersonRow *row, const QString &address, const QString &title) {
        if (m_pictureOf) row->setPicture(m_pictureOf(address));
        row->setActions({{":/icons/play.svg", tr("Join %1").arg(placeName(title, address)),
            [this, address, title]() { emit joinRequested(address, title); }, PersonRow::Kind::Join}});
    };
    const auto addPlaces = [this, joinTo]() {
        if (m_places.isEmpty() || !needsPlaces()) return;
        int players = 0;
        for (const Place &place : std::as_const(m_places)) players += place.players;
        addGroup(tr("Playing now"), players);
        for (const Place &place : std::as_const(m_places)) {
            auto *row = new PersonRow(placeName(place.title, place.address));
            row->setFaceless();
            row->setLine(tr("%n player(s)", nullptr, place.players));
            joinTo(row, place.address, place.title);
            const QString address = place.address;
            connect(row, &PersonRow::clicked, this, [this, address]() { emit placeRequested(address); });
            m_rows->addWidget(row);
        }
    };
    if (!signedIn) {
        addPlaces();
        m_rows->addStretch();
        return;
    }

    const auto menuOn = [this](PersonRow *row, std::function<void(QMenu *)> fill) {
        row->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(row, &QWidget::customContextMenuRequested, this, [this, fill]() {
            QMenu menu(this);
            fill(&menu);
            menu.exec(QCursor::pos());
        });
    };
    const auto addChat = [this](PersonRow *row, qint64 chat, int unread) {
        if (unread > 0 && !read(chat)) row->setBadge(unread > 99 ? QStringLiteral("99+") : QString::number(unread));
        row->setOpen(chat && m_openChats.contains(chat));
        row->setNarrow(m_narrow);
        if (chat) m_chatRows.insert(chat, row);
        m_rows->addWidget(row);
    };
    const auto addCrew = [this, menuOn, addChat, joinTo](const Crew &crew) {
        auto *row = new PersonRow(crew.name);
        const qint64 chat = crew.chat;
        row->setFaces(m_social->facesOf(crew));
        row->setLine(lineOf(crew));
        if (!crew.place.isEmpty()) joinTo(row, crew.place, crew.placeTitle);
        connect(row, &PersonRow::clicked, this, [this, chat]() { emit chatRequested(chat); });
        menuOn(row, [this, chat](QMenu *menu) { fillCrewMenu(menu, chat); });
        addChat(row, chat, crew.unread);
    };
    const auto addPerson = [this, menuOn, addChat, joinTo](const Friend &person) {
        auto *row = new PersonRow(person.name);
        const qint64 id = person.id;
        row->setStatus(person.status);
        row->setFaces({m_social->faceOf(id)});
        row->setLine(lineOf(person));
        if (!person.address.isEmpty()) joinTo(row, person.address, person.title);
        connect(row, &PersonRow::clicked, this, [this, id]() { openChat(id); });
        menuOn(row, [this, id](QMenu *menu) { fillFriendMenu(menu, id); });
        addChat(row, person.chat, person.unread);
    };

    struct Request
    {
        qint64 id;
        QString name;
        QString hint;
        QList<PersonRow::Action> answers;
    };
    QList<Request> asked, sent;
    for (const FriendRequest &request : m_social->requests()) {
        const qint64 id = request.id;
        const auto refuse = [this, id]() { perform("remove", {{"id", id}}); };
        if (!request.incoming) {
            sent.append({id, request.name, {}, {{":/close.svg", tr("Cancel request"), refuse}}});
            continue;
        }
        asked.append({id, request.name, {}, {{"check", tr("Accept"), [this, id]() { perform("accept", {{"id", id}}); }, PersonRow::Kind::Word},
            {":/close.svg", tr("Decline"), refuse}, {"ban", tr("Block"), [this, id]() { perform("block", {{"id", id}}); }}}});
    }
    for (const FriendHint &hint : m_social->hints()) {
        const qint64 id = hint.id;
        const QString server = hint.server;
        asked.append({id, hint.name, tr("You added %1 on %2. Add them here too?").arg(hint.name, placeName({}, server)),
            {{"user-plus", tr("Add"), [this, id]() { perform("hint/answer", {{"id", id}, {"accept", true}}); }, PersonRow::Kind::Word},
            {":/close.svg", tr("Ignore"), [this, id]() { perform("hint/answer", {{"id", id}}); }},
            {"bell-off", tr("Don't ask again on this server"), [this, server]() { perform("hint/answer", {{"mute", server}}); }}}});
    }
    const auto answerIn = [](QMenu *menu, const Request &request) {
        for (const PersonRow::Action &answer : request.answers)
            Theme::decorate(menu->addAction(answer.text, menu, answer.run), answer.icon == ":/close.svg" ? QStringLiteral("times") : answer.icon);
    };
    const auto addRequest = [this, menuOn, answerIn](const Request &request) {
        auto *row = new PersonRow(request.name);
        row->setFaces({m_social->faceOf(request.id)});
        row->setActions(request.answers.mid(0, 2));
        if (!request.hint.isEmpty()) row->setToolTip(Qt::convertFromPlainText(request.hint));
        menuOn(row, [answerIn, request](QMenu *menu) { answerIn(menu, request); });
        m_rows->addWidget(row);
    };

    QList<const Crew *> crews, writing;
    QList<const Friend *> unread, online, offline;
    const auto written = [this](qint64 chat, int count) { return count > 0 && !read(chat); };
    for (const Crew &crew : m_social->crews()) (written(crew.chat, crew.unread) ? writing : crews).append(&crew);
    for (const Friend &person : m_social->friends()) (written(person.chat, person.unread) ? unread : person.online() ? online : offline).append(&person);
    std::stable_sort(online.begin(), online.end(), [](const Friend *a, const Friend *b) { return !a->address.isEmpty() && b->address.isEmpty(); });

    if (const int count = int(unread.size() + writing.size()); count > 0) {
        addGroup(tr("New messages"), count);
        for (const Friend *person : std::as_const(unread)) addPerson(*person);
        for (const Crew *crew : std::as_const(writing)) addCrew(*crew);
    }
    if (!asked.isEmpty()) {
        addGroup(tr("Requests"), int(asked.size()));
        if (m_narrow) {
            auto *row = new PersonRow(tr("Requests"));
            row->setFaces({Theme::glyph("user", QColor(Theme::color("muted")), 96, 1)});
            row->setBadge(QString::number(asked.size()));
            row->setNarrow(true);
            connect(row, &PersonRow::clicked, this, [this, row, asked, answerIn]() {
                QMenu menu(this);
                for (const Request &request : asked) {
                    QMenu *one = menu.addMenu(menuText(request.name));
                    Theme::decorate(one->menuAction(), "user");
                    answerIn(one, request);
                }
                menu.exec(row->mapToGlobal(QPoint(-menu.sizeHint().width(), 0)));
            });
            m_rows->addWidget(row);
        } else {
            for (const Request &request : std::as_const(asked)) addRequest(request);
        }
    }
    if (!online.isEmpty()) addGroup(tr("Online"), int(online.size()));
    for (const Friend *person : std::as_const(online)) addPerson(*person);
    if (connected) addPlaces();
    if (!crews.isEmpty()) addGroup(tr("Crews"), int(crews.size()));
    for (const Crew *crew : std::as_const(crews)) addCrew(*crew);
    if (!offline.isEmpty()) addGroup(tr("Offline"), int(offline.size()));
    for (const Friend *person : std::as_const(offline)) addPerson(*person);
    if (!sent.isEmpty() && !m_narrow) {
        addGroup(tr("Sent requests"), int(sent.size()));
        for (const Request &request : std::as_const(sent)) addRequest(request);
    }
    m_rows->addStretch();
}

void FriendsPanel::perform(const QString &action, const QJsonObject &body)
{
    const std::pair call(action, body);
    if (m_running.contains(call)) return;
    m_running.append(call);
    m_social->call(action, body, [this, call](bool ok, const QJsonObject &, const QString &error) {
        m_running.removeOne(call);
        if (!ok) Dialogs::warning(this, tr("Friends"), error);
    });
}

void FriendsPanel::withChat(qint64 friendId, std::function<void(qint64)> then)
{
    const Friend *person = m_social->friendOf(friendId);
    if (!person) return;
    if (person->chat) {
        then(person->chat);
        return;
    }
    m_social->call("open", {{"id", friendId}}, [this, then](bool ok, const QJsonObject &body, const QString &error) {
        if (ok) then(body.value("chat").toInteger());
        else Dialogs::warning(this, tr("Chat"), error);
    });
}

void FriendsPanel::openChat(qint64 friendId)
{
    withChat(friendId, [this](qint64 chat) { emit chatRequested(chat); });
}

void FriendsPanel::addFriend()
{
    const auto name = Dialogs::text(this, tr("Add a friend"), tr("The name of their OpenKogama account:"), tr("Add"), NameLimit);
    if (name) perform("add", {{"name", *name}});
}

void FriendsPanel::newCrew()
{
    const auto name = Dialogs::text(this, tr("New crew"), tr("Name of the crew:"), tr("Create"), CrewNameLimit);
    if (!name) return;
    m_social->call("crew", {{"name", *name}}, [this](bool ok, const QJsonObject &body, const QString &error) {
        if (ok) emit chatRequested(body.value("chat").toInteger());
        else Dialogs::warning(this, tr("New crew"), error);
    });
}

void FriendsPanel::fillMenu()
{
    QMenu *menu = m_menu;
    menu->clear();
    const QList<std::pair<QString, QString>> states = {{"online", tr("Online")}, {"away", tr("Away")}, {"invisible", tr("Invisible")}};
    for (const auto &state : states) {
        const QString id = state.first;
        QAction *action = menu->addAction(state.second, this, [this, id]() { m_social->setStatus(id); });
        action->setIcon(statusIcon(id));
        action->setCheckable(true);
        action->setChecked(id == m_social->status());
    }
    menu->addSeparator();
    QAction *head = menu->addAction(tr("Picture from your avatar"), this, [this]() {
        if (m_headReady && m_headReady()) emit headRequested();
        else Dialogs::information(this, tr("Picture from your avatar"), tr("Open your worlds and pick an avatar first."));
    });
    head->setEnabled(m_social->connected());
    Theme::decorate(head, "user");
    if (m_social->hasPicture()) Theme::decorate(menu->addAction(tr("Remove picture"), this, [this]() { setPicture({}); }), "trash");
    menu->addSeparator();
    const bool notified = Settings::socialNotifications();
    Theme::decorate(menu->addAction(notified ? tr("Turn off notifications") : tr("Turn on notifications"), this,
        [notified]() { Settings::setSocialNotifications(!notified); }), notified ? "bell-off" : "bell");
    if (m_social->blocked().isEmpty()) return;
    QMenu *blocked = menu->addMenu(tr("Blocked players"));
    Theme::decorate(blocked->menuAction(), "ban");
    for (const Person &person : m_social->blocked()) {
        const qint64 id = person.id;
        QMenu *one = blocked->addMenu(menuText(person.name));
        Theme::decorate(one->menuAction(), "user");
        Theme::decorate(one->addAction(tr("Unblock"), this, [this, id]() { perform("unblock", {{"id", id}}); }), "check");
    }
}

void FriendsPanel::setPicture(const QImage &picture)
{
    m_social->setPicture(picture, [this](bool ok, const QJsonObject &, const QString &error) {
        if (!ok) Dialogs::warning(this, tr("Picture"), error);
    });
}

void FriendsPanel::sendInvite(qint64 chat)
{
    QString title;
    const QString address = m_invite ? m_invite(&title) : QString();
    if (!address.isEmpty()) perform("send", {{"chat", chat}, {"kind", "join"}, {"text", title}, {"link", address}});
}

void FriendsPanel::share(qint64 friendId, qint64 chat, const QString &name, const QString &link)
{
    auto deliver = [this, name, link](qint64 target) {
        m_social->call("send", {{"chat", target}, {"kind", "share"}, {"text", name}, {"link", link}}, [this, target](bool ok, const QJsonObject &, const QString &error) {
            if (ok) emit chatRequested(target);
            else Dialogs::warning(this, tr("Chat"), error);
        });
    };
    if (chat) deliver(chat);
    else withChat(friendId, deliver);
}

void FriendsPanel::fillFriendMenu(QMenu *menu, qint64 friendId, bool inChat)
{
    const Friend *person = m_social->friendOf(friendId);
    if (!person) return;
    const QString name = person->name;
    if (!person->address.isEmpty() && !inChat) {
        const QString address = person->address, title = person->title;
        Theme::decorate(menu->addAction(tr("Join"), this, [this, address, title]() { emit joinRequested(address, title); }), "play");
    }
    if (!inChat) Theme::decorate(menu->addAction(tr("Chat"), this, [this, friendId]() { openChat(friendId); }), "comment");
    QString title;
    QAction *invite = menu->addAction(tr("Invite to your game"), this, [this, friendId]() {
        withChat(friendId, [this](qint64 chat) { sendInvite(chat); });
    });
    invite->setEnabled(m_invite && !m_invite(&title).isEmpty());
    Theme::decorate(invite, "gamepad");
    QMenu *crews = nullptr;
    for (const Crew &crew : m_social->crews()) {
        if (holds(crew, friendId)) continue;
        if (!crews) {
            crews = menu->addMenu(tr("Add to crew"));
            Theme::decorate(crews->menuAction(), "users");
        }
        const qint64 chat = crew.chat;
        Theme::decorate(crews->addAction(menuText(crew.name), this, [this, chat, friendId]() { perform("crew/add", {{"chat", chat}, {"id", friendId}}); }), "users");
    }
    menu->addSeparator();
    addMute(menu, QStringLiteral("friend-%1").arg(friendId));
    Theme::decorate(menu->addAction(tr("Remove friend..."), this, [this, friendId, name]() {
        if (Dialogs::question(this, tr("Remove friend"), tr("Remove %1 from your friends?").arg(name)) == QMessageBox::Yes)
            perform("remove", {{"id", friendId}});
    }), "user-times");
    Theme::decorate(menu->addAction(tr("Block..."), this, [this, friendId, name]() {
        if (Dialogs::question(this, tr("Block"), tr("Block %1? They won't be able to add or message you.").arg(name)) == QMessageBox::Yes)
            perform("block", {{"id", friendId}});
    }), "ban");
}

void FriendsPanel::addMute(QMenu *menu, const QString &key)
{
    const bool muted = Settings::socialMuted(key);
    Theme::decorate(menu->addAction(muted ? tr("Unmute") : tr("Mute"), this, [key, muted]() { Settings::setSocialMuted(key, !muted); }),
        muted ? "bell" : "bell-off");
}

void FriendsPanel::fillCrewMenu(QMenu *menu, qint64 chat)
{
    const Crew *crew = m_social->crewIn(chat);
    if (!crew) return;
    const bool owner = crew->owner == m_social->id();
    const QString name = crew->name;
    QString title;
    const QString address = m_invite ? m_invite(&title) : QString();
    QAction *invite = menu->addAction(tr("Invite to your game"), this, [this, chat]() { sendInvite(chat); });
    invite->setEnabled(!address.isEmpty());
    Theme::decorate(invite, "gamepad");
    QAction *settle = menu->addAction(tr("Pin your game"), this, [this, chat, address, title]() {
        perform("crew/place", {{"chat", chat}, {"address", address}, {"title", title}});
    });
    settle->setEnabled(!address.isEmpty());
    Theme::decorate(settle, "map-marker");
    if (!crew->place.isEmpty())
        Theme::decorate(menu->addAction(tr("Unpin the game"), this, [this, chat]() { perform("crew/place", {{"chat", chat}}); }), "times");
    menu->addSeparator();
    QMenu *add = menu->addMenu(tr("Add a friend"));
    for (const Friend &person : m_social->friends()) {
        if (holds(*crew, person.id)) continue;
        const qint64 id = person.id;
        Theme::decorate(add->addAction(menuText(person.name), this, [this, chat, id]() { perform("crew/add", {{"chat", chat}, {"id", id}}); }), "user");
    }
    add->setEnabled(!add->isEmpty());
    Theme::decorate(add->menuAction(), "user-plus");
    QMenu *members = menu->addMenu(tr("Players"));
    Theme::decorate(members->menuAction(), "users");
    for (const Person &member : crew->members) {
        if (!owner || member.id == m_social->id()) {
            QAction *name = members->addAction(menuText(member.name));
            name->setEnabled(false);
            Theme::decorate(name, "user");
            continue;
        }
        const qint64 id = member.id;
        QMenu *one = members->addMenu(menuText(member.name));
        Theme::decorate(one->menuAction(), "user");
        Theme::decorate(one->addAction(tr("Remove from the crew"), this, [this, chat, id]() { perform("crew/kick", {{"chat", chat}, {"id", id}}); }), "user-times");
    }
    menu->addSeparator();
    if (owner)
        Theme::decorate(menu->addAction(tr("Rename..."), this, [this, chat, name]() {
            const auto chosen = Dialogs::text(this, tr("Rename crew"), tr("Name of the crew:"), tr("Rename"), CrewNameLimit, name);
            if (chosen) perform("crew/name", {{"chat", chat}, {"name", *chosen}});
        }), "pencil");
    addMute(menu, QStringLiteral("crew-%1").arg(chat));
    Theme::decorate(menu->addAction(tr("Leave..."), this, [this, chat, name]() {
        if (Dialogs::question(this, tr("Leave crew"), tr("Leave %1?").arg(name)) == QMessageBox::Yes)
            perform("crew/leave", {{"chat", chat}});
    }), "sign-out");
}
