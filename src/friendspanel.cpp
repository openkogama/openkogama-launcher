#include "friendspanel.h"
#include "account.h"
#include "dialogs.h"
#include "personrow.h"
#include "settings.h"
#include "social.h"
#include "theme.h"
#include "tunnel.h"

#include <QCursor>
#include <QDesktopServices>
#include <QEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace {

constexpr int NameLimit = 20;
constexpr int CrewNameLimit = 30;
const QColor Green(0x8b, 0xc3, 0x4a);
const QColor Amber(0xff, 0xc1, 0x07);
const QColor Grey(0x80, 0x80, 0x80);

QIcon dot(const QColor &color)
{
    QPixmap pixmap(24, 24);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(5, 5, 14, 14);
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
    , m_foot(new QWidget)
    , m_bar(new QWidget)
    , m_me(new QVBoxLayout(m_bar))
    , m_add(new QToolButton)
    , m_fold(new QToolButton)
    , m_scroll(new QScrollArea)
    , m_list(new QWidget)
    , m_rows(new QVBoxLayout(m_list))
    , m_note(new QLabel)
    , m_signIn(new QPushButton)
{
    setObjectName("friendsPanel");
    setAttribute(Qt::WA_StyledBackground);
    m_menu->setObjectName("statusMenu");
    m_foot->setFixedHeight(0);
    m_bar->setObjectName("friendsMeBar");
    m_bar->setAttribute(Qt::WA_StyledBackground);
    m_me->setContentsMargins(0, 1, 0, 0);
    m_me->setSpacing(0);
    m_add->setObjectName("friendsAdd");
    m_add->setIcon(Theme::icon(":/icons/user-plus.svg"));
    m_add->setIconSize(QSize(16, 16));
    m_add->setLayoutDirection(Qt::RightToLeft);
    m_add->setPopupMode(QToolButton::InstantPopup);
    m_add->setMenu(new QMenu(m_add));
    m_add->menu()->setLayoutDirection(Qt::LeftToRight);
    connect(m_add->menu(), &QMenu::aboutToShow, this, [this]() {
        m_add->menu()->clear();
        Theme::decorate(m_add->menu()->addAction(tr("Add a friend..."), this, &FriendsPanel::addFriend), "user-plus");
        QAction *crew = m_add->menu()->addAction(tr("New crew..."), this, &FriendsPanel::newCrew);
        crew->setEnabled(!m_social->friends().isEmpty());
        Theme::decorate(crew, "users");
    });

    m_fold->setObjectName("friendsFold");
    m_fold->setIconSize(QSize(14, 14));
    connect(m_fold, &QToolButton::clicked, this, &FriendsPanel::foldRequested);

    auto *head = new QHBoxLayout;
    head->setContentsMargins(4, 8, 4, 0);
    head->setSpacing(0);
    head->addWidget(m_add);
    head->addStretch();
    head->addWidget(m_fold);

    m_note->setObjectName("friendsNote");
    m_note->setWordWrap(true);
    m_note->setTextFormat(Qt::PlainText);
    m_note->setContentsMargins(8, 4, 8, 4);
    auto *signRow = new QHBoxLayout;
    signRow->setContentsMargins(8, 4, 8, 4);
    signRow->addWidget(m_signIn);
    signRow->addStretch();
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
    layout->setContentsMargins(1, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(head);
    layout->addWidget(m_note);
    layout->addLayout(signRow);
    layout->addWidget(m_scroll, 1);
    layout->addWidget(m_foot);
    layout->addWidget(m_bar);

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

void FriendsPanel::setFoot(int height)
{
    m_foot->setFixedHeight(height);
}

int FriendsPanel::meHeight() const
{
    return Account::name().isEmpty() ? 0 : PersonRow::RowHeight + 1;
}

void FriendsPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) rebuild();
    if (event->type() == QEvent::StyleChange) {
        m_add->setIcon(Theme::icon(":/icons/user-plus.svg"));
        m_fold->setIcon(Theme::icon(m_narrow ? ":/icons/unfold.svg" : ":/icons/fold.svg"));
    }
}

void FriendsPanel::rebuild()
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
        me->setObjectName("friendsMe");
        me->setNarrow(m_narrow);
        me->setFace(m_social->faceOf(m_social->id()));
        me->setStatus(!connected || status == "invisible" ? QString() : status);
        if (!connected) me->setLine(tr("Connecting..."));
        else if (status == "away") me->setLine(tr("Away"), Amber);
        else if (status == "invisible") me->setLine(tr("Invisible"));
        else me->setLine(tr("Online"), Green);
        me->setToolTip(tr("Your status and picture"));
        auto show = [this, me]() {
            fillMenu();
            m_menu->popup(me->mapToGlobal(QPoint(0, -m_menu->sizeHint().height())));
        };
        me->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(me, &PersonRow::clicked, this, show);
        connect(me, &QWidget::customContextMenuRequested, this, show);
        m_me->addWidget(me);
    }
    m_add->setText(tr("Friends"));
    m_add->setToolButtonStyle(m_narrow ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    m_add->setToolTip(tr("Add a friend or start a crew"));
    m_add->setVisible(signedIn && connected && !(m_narrow && m_foldable));
    m_fold->setIcon(Theme::icon(m_narrow ? ":/icons/unfold.svg" : ":/icons/fold.svg"));
    m_fold->setToolTip(m_narrow ? tr("Expand") : tr("Collapse"));
    m_fold->setAccessibleName(m_fold->toolTip());
    m_fold->setVisible(m_foldable);

    const bool alone = signedIn && connected && m_social->friends().isEmpty() && m_social->requests().isEmpty()
        && m_social->hints().isEmpty() && m_social->crews().isEmpty();
    m_note->setText(signedIn ? tr("Add a friend by their name to see what they play and join them.")
                             : tr("Sign in to see what your friends play, join them and chat."));
    m_note->setVisible((!signedIn || alone) && !m_narrow);
    m_signIn->setText(signedIn ? tr("Add a friend...") : tr("Sign in"));
    m_signIn->setVisible((!signedIn || alone) && !m_narrow);

    const int scrolled = m_scroll->verticalScrollBar()->value();
    while (QLayoutItem *item = m_rows->takeAt(0)) {
        if (QWidget *row = item->widget()) {
            row->hide();
            row->deleteLater();
        }
        delete item;
    }
    if (!signedIn) return;

    auto add = [this](const QString &name) {
        auto *row = new PersonRow(name);
        row->setNarrow(m_narrow);
        row->setContextMenuPolicy(Qt::CustomContextMenu);
        m_rows->addWidget(row);
        return row;
    };
    auto menuOn = [this](PersonRow *row, std::function<void(QMenu *)> fill) {
        connect(row, &QWidget::customContextMenuRequested, this, [this, fill]() {
            QMenu menu(this);
            fill(&menu);
            menu.exec(QCursor::pos());
        });
    };

    for (const FriendHint &hint : m_social->hints()) {
        PersonRow *row = add(hint.name);
        const qint64 id = hint.id;
        const QString server = hint.server;
        row->setLinks({{tr("Ask"), [this, id]() { perform("hint/answer", {{"id", id}, {"accept", true}}); }},
            {tr("Ignore"), [this, id]() { perform("hint/answer", {{"id", id}}); }}});
        row->setToolTip(tr("You added %1 in the game on %2. Send the friend request?").arg(hint.name, placeName({}, server)));
        menuOn(row, [this, server](QMenu *menu) {
            Theme::decorate(menu->addAction(tr("Never ask from this server"), this, [this, server]() { perform("hint/answer", {{"mute", server}}); }), "bell-off");
        });
    }
    for (const FriendRequest &request : m_social->requests()) {
        PersonRow *row = add(request.name);
        const qint64 id = request.id;
        if (!request.incoming) {
            row->setLinks({{tr("Cancel request"), [this, id]() { perform("remove", {{"id", id}}); }}});
            continue;
        }
        row->setLinks({{tr("Accept"), [this, id]() { perform("accept", {{"id", id}}); }},
            {tr("Decline"), [this, id]() { perform("remove", {{"id", id}}); }}});
        menuOn(row, [this, id](QMenu *menu) {
            Theme::decorate(menu->addAction(tr("Accept"), this, [this, id]() { perform("accept", {{"id", id}}); }), "check");
            Theme::decorate(menu->addAction(tr("Decline"), this, [this, id]() { perform("remove", {{"id", id}}); }), "times");
            Theme::decorate(menu->addAction(tr("Block"), this, [this, id]() { perform("block", {{"id", id}}); }), "ban");
        });
    }
    for (const Crew &crew : m_social->crews()) {
        PersonRow *row = add(crew.name);
        row->setUnread(crew.unread);
        const qint64 chat = crew.chat;
        if (crew.place.isEmpty()) {
            row->setLine(tr("%n player(s)", nullptr, int(crew.members.size())));
        } else {
            const QString address = crew.place, title = crew.placeTitle;
            row->setLinks({{tr("Join %1").arg(placeName(title, address)), [this, address, title]() { emit joinRequested(address, title); }}});
        }
        connect(row, &PersonRow::clicked, this, [this, chat]() { emit chatRequested(chat); });
        menuOn(row, [this, chat](QMenu *menu) { fillCrewMenu(menu, chat); });
    }
    for (const Friend &person : m_social->friends()) {
        PersonRow *row = add(person.name);
        row->setStatus(person.status);
        row->setFace(m_social->faceOf(person.id));
        row->setUnread(person.unread);
        const qint64 id = person.id;
        if (!person.address.isEmpty()) {
            const QString address = person.address, title = person.title;
            row->setLinks({{tr("Join %1").arg(placeName(title, address)), [this, address, title]() { emit joinRequested(address, title); }}});
        } else if (!person.kind.isEmpty()) {
            row->setLine(person.kind == "build" ? tr("Building") : person.kind == "avatar" ? tr("Editing an avatar") : tr("Playing"), Green);
        } else if (person.status == "online") {
            row->setLine(tr("Online"), Green);
        } else if (person.status == "away") {
            row->setLine(tr("Away"), Amber);
        } else {
            row->setLine(tr("Offline"));
        }
        connect(row, &PersonRow::clicked, this, [this, id]() { openChat(id); });
        menuOn(row, [this, id](QMenu *menu) { fillFriendMenu(menu, id); });
    }
    m_rows->addStretch();
    QTimer::singleShot(0, m_scroll, [this, scrolled]() { m_scroll->verticalScrollBar()->setValue(scrolled); });
}

void FriendsPanel::perform(const QString &action, const QJsonObject &body)
{
    m_social->call(action, body, [this](bool ok, const QJsonObject &, const QString &error) {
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
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Add a friend"), tr("The name of their OpenKogama account:"), QLineEdit::Normal, {}, &ok).trimmed();
    if (ok && !name.isEmpty()) perform("add", {{"name", name.left(NameLimit)}});
}

void FriendsPanel::newCrew()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New crew"), tr("Name of the crew:"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    m_social->call("crew", {{"name", name.left(CrewNameLimit)}}, [this](bool ok, const QJsonObject &body, const QString &error) {
        if (ok) emit chatRequested(body.value("chat").toInteger());
        else Dialogs::warning(this, tr("New crew"), error);
    });
}

void FriendsPanel::unblock()
{
    QStringList names;
    for (const Person &person : m_social->blocked()) names << person.name;
    bool ok = false;
    const QString name = QInputDialog::getItem(this, tr("Blocked players"), tr("Unblock:"), names, 0, false, &ok);
    if (!ok) return;
    for (const Person &person : m_social->blocked()) {
        if (person.name != name) continue;
        perform("unblock", {{"id", person.id}});
        return;
    }
}

void FriendsPanel::fillMenu()
{
    QMenu *menu = m_menu;
    menu->clear();
    const QList<std::pair<QString, QString>> states = {{"online", tr("Online")}, {"away", tr("Away")}, {"invisible", tr("Invisible")}};
    for (const auto &state : states) {
        const QString id = state.first;
        QAction *action = menu->addAction(state.second, this, [this, id]() { m_social->setStatus(id); });
        action->setIcon(dot(id == "invisible" ? Grey : id == "away" ? Amber : Green));
        action->setCheckable(true);
        action->setChecked(id == m_social->status());
    }
    menu->addSeparator();
    QAction *head = menu->addAction(tr("Picture from your avatar"), this, &FriendsPanel::headRequested);
    head->setEnabled(m_social->connected() && m_headReady && m_headReady());
    Theme::decorate(head, "user");
    if (m_social->hasPicture()) Theme::decorate(menu->addAction(tr("Remove picture"), this, [this]() { setPicture({}); }), "trash");
    menu->addSeparator();
    const bool notified = Settings::socialNotifications();
    Theme::decorate(menu->addAction(notified ? tr("Turn off notifications") : tr("Turn on notifications"), this,
        [notified]() { Settings::setSocialNotifications(!notified); }), notified ? "bell-off" : "bell");
    if (!m_social->blocked().isEmpty())
        Theme::decorate(menu->addAction(tr("Blocked players..."), this, &FriendsPanel::unblock), "ban");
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

void FriendsPanel::fillFriendMenu(QMenu *menu, qint64 friendId)
{
    const Friend *person = m_social->friendOf(friendId);
    if (!person) return;
    const QString name = person->name;
    if (!person->address.isEmpty()) {
        const QString address = person->address, title = person->title;
        Theme::decorate(menu->addAction(tr("Join"), this, [this, address, title]() { emit joinRequested(address, title); }), "play");
    }
    Theme::decorate(menu->addAction(tr("Chat"), this, [this, friendId]() { openChat(friendId); }), "comment");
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
        crews->addAction(menuText(crew.name), this, [this, chat, friendId]() { perform("crew/add", {{"chat", chat}, {"id", friendId}}); });
    }
    menu->addSeparator();
    addMute(menu, QStringLiteral("friend-%1").arg(friendId));
    Theme::decorate(menu->addAction(tr("Remove friend..."), this, [this, friendId, name]() {
        if (Dialogs::question(this, tr("Remove friend"), tr("Remove %1 from your friends?").arg(name)) == QMessageBox::Yes)
            perform("remove", {{"id", friendId}});
    }), "user-times");
    Theme::decorate(menu->addAction(tr("Block..."), this, [this, friendId, name]() {
        if (Dialogs::question(this, tr("Block"), tr("Block %1? They will not be able to add you or write to you.").arg(name)) == QMessageBox::Yes)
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
    QAction *settle = menu->addAction(tr("Make your game the crew's place"), this, [this, chat, address, title]() {
        perform("crew/place", {{"chat", chat}, {"address", address}, {"title", title}});
    });
    settle->setEnabled(!address.isEmpty());
    Theme::decorate(settle, "map-marker");
    if (!crew->place.isEmpty())
        Theme::decorate(menu->addAction(tr("Clear the crew's place"), this, [this, chat]() { perform("crew/place", {{"chat", chat}}); }), "times");
    menu->addSeparator();
    QMenu *add = menu->addMenu(tr("Add a friend"));
    for (const Friend &person : m_social->friends()) {
        if (holds(*crew, person.id)) continue;
        const qint64 id = person.id;
        add->addAction(menuText(person.name), this, [this, chat, id]() { perform("crew/add", {{"chat", chat}, {"id", id}}); });
    }
    add->setEnabled(!add->isEmpty());
    Theme::decorate(add->menuAction(), "user-plus");
    QMenu *members = menu->addMenu(tr("Players"));
    Theme::decorate(members->menuAction(), "users");
    for (const Person &member : crew->members) {
        if (!owner || member.id == m_social->id()) {
            members->addAction(menuText(member.name))->setEnabled(false);
            continue;
        }
        const qint64 id = member.id;
        members->addMenu(menuText(member.name))->addAction(tr("Remove from the crew"), this, [this, chat, id]() { perform("crew/kick", {{"chat", chat}, {"id", id}}); });
    }
    menu->addSeparator();
    if (owner)
        Theme::decorate(menu->addAction(tr("Rename..."), this, [this, chat, name]() {
            bool ok = false;
            const QString chosen = QInputDialog::getText(this, tr("Rename crew"), tr("Name of the crew:"), QLineEdit::Normal, name, &ok).trimmed();
            if (ok && !chosen.isEmpty()) perform("crew/name", {{"chat", chat}, {"name", chosen.left(CrewNameLimit)}});
        }), "pencil");
    addMute(menu, QStringLiteral("crew-%1").arg(chat));
    Theme::decorate(menu->addAction(tr("Leave..."), this, [this, chat, name]() {
        if (Dialogs::question(this, tr("Leave crew"), tr("Leave %1?").arg(name)) == QMessageBox::Yes)
            perform("crew/leave", {{"chat", chat}});
    }), "sign-out");
}
