#include "eventballot.h"
#include "account.h"
#include "dialogs.h"
#include "settings.h"
#include "tilegrid.h"

#include <QBoxLayout>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QEvent>
#include <QFrame>
#include <QIcon>
#include <QJsonDocument>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QStyle>
#include <algorithm>
#include <memory>

namespace {

constexpr int Timeout = 15000;
constexpr int Found = 200;
constexpr int Unauthorized = 401;
constexpr int Forbidden = 403;
constexpr qint64 MaxList = 1024 * 1024;
constexpr qint64 MaxPicture = 5 * 1024 * 1024;
constexpr int MaxWidth = 900;
constexpr int MinSide = 250;
constexpr int Gap = 16;
constexpr int Padding = 12;
constexpr int AboutLines = 5;
constexpr int RefreshEvery = 30000;
constexpr int BeatEvery = 14000;
constexpr QSize PictureRatio(16, 9);
constexpr QSize RowPicture(112, 63);

QUrl mapUrl(int id, const QString &part)
{
    return QUrl(Settings::accountsUrl() + "/event/maps/" + QString::number(id) + "/" + part);
}

int statusOf(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

QLabel *plainLabel(const char *name = nullptr)
{
    auto *label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    if (name) label->setObjectName(name);
    return label;
}

void embolden(QLabel *label)
{
    QFont bold = label->font();
    bold.setBold(true);
    label->setFont(bold);
}

void setPrimary(QPushButton *button, bool primary)
{
    if (button->property("primary").toBool() == primary) return;
    button->setProperty("primary", primary);
    button->style()->unpolish(button);
    button->style()->polish(button);
}

}

EventBallot::EventBallot(QWidget *parent)
    : QWidget(parent)
    , m_net(new QNetworkAccessManager(this))
    , m_theme(plainLabel())
    , m_intro(plainLabel())
    , m_note(plainLabel())
    , m_begin(new QPushButton)
    , m_pair(new QWidget)
    , m_sides(new QBoxLayout(QBoxLayout::LeftToRight))
    , m_count(plainLabel("ballotDetail"))
    , m_skip(new QPushButton)
    , m_ranking(new QVBoxLayout)
{
    setMaximumWidth(MaxWidth);
    embolden(m_theme);
    m_begin->setProperty("primary", true);
    m_skip->setObjectName("ballotMore");
    m_skip->setFlat(true);
    m_skip->setCursor(Qt::PointingHandCursor);
    m_sides->setContentsMargins(0, 0, 0, 0);
    m_sides->setSpacing(Gap);
    for (int i = 0; i < 2; ++i) m_side.append(addSide());

    auto *below = new QHBoxLayout;
    below->addWidget(m_count, 1);
    below->addWidget(m_skip);
    auto *pair = new QVBoxLayout(m_pair);
    pair->setContentsMargins(0, 8, 0, 8);
    pair->setSpacing(8);
    pair->addLayout(m_sides);
    pair->addLayout(below);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(m_theme);
    layout->addWidget(m_intro);
    layout->addWidget(m_note);
    layout->addWidget(m_begin, 0, Qt::AlignLeft);
    layout->addWidget(m_pair);
    m_ranking->setSpacing(6);
    layout->addLayout(m_ranking);

    m_refresh.setInterval(RefreshEvery);
    connect(&m_refresh, &QTimer::timeout, this, [this]() {
        if (isVisible() && m_open && m_dealt && m_playing == 0 && !m_sending) loadPair();
    });
    m_refresh.start();
    connect(m_begin, &QPushButton::clicked, this, [this]() {
        if (m_needsEmail) QDesktopServices::openUrl(QUrl(Settings::accountsSite()));
        else emit signInNeeded();
    });
    connect(m_skip, &QPushButton::clicked, this, [this]() { send("/event/duel?skip=1", true); });
    connect(Account::events(), &AccountEvents::changed, this, [this]() {
        m_dealt = false;
        loadPair();
    });
    updateTexts();
}

EventBallot::Side EventBallot::addSide()
{
    const int index = int(m_side.size());
    Side side;
    side.frame = new QFrame(this);
    side.frame->setObjectName("ballotCard");
    side.frame->setMinimumWidth(1);
    side.picture = new QLabel;
    side.picture->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    side.name = plainLabel();
    embolden(side.name);
    side.note = plainLabel("ballotDetail");
    side.about = plainLabel();
    side.about->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    side.more = new QPushButton;
    side.more->setObjectName("ballotMore");
    side.more->setFlat(true);
    side.more->setCheckable(true);
    side.more->setCursor(Qt::PointingHandCursor);
    side.play = new QPushButton;
    side.choose = new QPushButton;

    auto *text = new QVBoxLayout;
    text->setContentsMargins(Padding, Padding - 2, Padding, Padding);
    text->setSpacing(4);
    text->addWidget(side.name);
    text->addWidget(side.note);
    text->addWidget(side.about);
    text->addWidget(side.more, 0, Qt::AlignLeft);
    text->addStretch();
    text->addSpacing(6);
    text->addWidget(side.play);
    text->addWidget(side.choose);
    auto *layout = new QVBoxLayout(side.frame);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);
    layout->addWidget(side.picture);
    layout->addLayout(text, 1);
    m_sides->addWidget(side.frame, 1);

    connect(side.more, &QPushButton::toggled, this, [this]() {
        updateTexts();
        arrange();
    });
    connect(side.play, &QPushButton::clicked, this, [this, index]() { play(m_side.at(index).id); });
    connect(side.choose, &QPushButton::clicked, this, [this, index]() {
        send("/event/duel?winner=" + QString::number(m_side.at(index).id), true);
    });
    return side;
}

void EventBallot::setOpen(bool open)
{
    if (m_open == open) return;
    m_open = open;
    if (m_loaded) load();
    updateTexts();
}

void EventBallot::setTheme(const QString &theme)
{
    m_themeName = theme;
    updateTexts();
}

void EventBallot::load()
{
    m_loaded = true;
    loadMaps();
}

QJsonObject EventBallot::mapOf(int id) const
{
    for (const QJsonValue &map : m_maps)
        if (map.toObject().value("id").toInt() == id) return map.toObject();
    return {};
}

void EventBallot::loadMaps()
{
    QNetworkRequest request{QUrl(Settings::accountsUrl() + "/event/maps")};
    request.setTransferTimeout(Timeout);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const bool ok = statusOf(reply) == Found && reply->bytesAvailable() <= MaxList;
        m_failed = !ok && m_maps.isEmpty();
        if (ok) {
            static const QRegularExpression plain(QRegularExpression::anchoredPattern("[a-z0-9-]{1,48}"));
            const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
            const QString contest = body.value("id").toString();
            m_contest = plain.match(contest).hasMatch() ? contest : QString();
            m_maps = body.value("maps").toArray();
            m_results = body.value("results").toBool();
            if (body.value("open").toBool()) loadPair();
            else if (m_results) presentRanking();
        }
        updateTexts();
    });
}

void EventBallot::loadPair()
{
    if (Account::name().isEmpty() || !m_open || m_maps.isEmpty()) {
        updateTexts();
        return;
    }
    QNetworkRequest request = Account::request("/event/duel");
    request.setTransferTimeout(Timeout);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const int status = statusOf(reply);
        const QByteArray data = reply->readAll();
        m_needsEmail = status == Forbidden && QJsonDocument::fromJson(data).object().value("email").toBool();
        if (status == Found) present(data);
        else if (status == Unauthorized) Account::expired();
        else m_failed = !m_dealt && !m_needsEmail;
        updateTexts();
    });
}

void EventBallot::send(const QString &path, bool answer)
{
    if (answer) {
        m_sending = true;
        m_problem.clear();
        updateTexts();
    }
    QNetworkRequest request = Account::request(path);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(Timeout);
    QNetworkReply *reply = m_net->post(request, QByteArray());
    connect(reply, &QNetworkReply::finished, this, [this, reply, answer]() {
        reply->deleteLater();
        if (answer) m_sending = false;
        const int status = statusOf(reply);
        if (status == Found) {
            present(reply->readAll());
            return;
        }
        updateTexts();
        if (status == Unauthorized) {
            Account::expired();
            emit signInNeeded();
        } else if (answer) {
            Dialogs::warning(this, tr("Vote"), Account::Reply{status, QJsonDocument::fromJson(reply->readAll()).object()}.error());
        }
    });
}

void EventBallot::present(const QByteArray &reply)
{
    const QJsonObject body = QJsonDocument::fromJson(reply).object();
    const QJsonArray maps = body.value("maps").toArray();
    m_judged = body.value("judged").toInt();
    m_skips = body.value("skips").toInt();
    m_dealt = true;
    m_failed = false;
    for (int i = 0; i < m_side.size(); ++i) {
        Side &side = m_side[i];
        const QJsonObject given = maps.at(i).toObject();
        const int id = given.value("id").toInt();
        side.played = given.value("played").toBool();
        side.here = given.value("here").toInt();
        if (id == side.id) continue;
        side.id = id;
        const QJsonObject map = mapOf(id);
        side.name->setText(map.value("name").toString());
        side.about->setText(map.value("about").toString().trimmed());
        side.more->setChecked(false);
        if (map.value("picture").toBool()) loadPicture(id);
    }
    updateTexts();
    arrange();
}

void EventBallot::presentRanking()
{
    while (QLayoutItem *item = m_ranking->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_places.clear();
    for (const QJsonValue &value : std::as_const(m_maps)) {
        const QJsonObject map = value.toObject();
        const int rank = map.value("rank").toInt();
        Place place;
        place.id = map.value("id").toInt();
        auto *row = new QFrame;
        row->setObjectName("ballotCard");
        row->setProperty("primary", rank == 1);
        auto *number = plainLabel();
        number->setText(QString::number(rank));
        number->setAlignment(Qt::AlignCenter);
        embolden(number);
        number->setFixedWidth(number->fontMetrics().horizontalAdvance("000"));
        place.picture = new QLabel;
        place.picture->setFixedSize(RowPicture);
        auto *name = plainLabel();
        name->setText(map.value("name").toString());
        embolden(name);
        place.by = plainLabel("ballotDetail");
        place.score = plainLabel("ballotDetail");
        auto *elo = plainLabel();
        elo->setText("Elo " + QString::number(map.value("elo").toInt()));
        elo->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        elo->setWordWrap(false);
        embolden(elo);
        place.add = new QPushButton;

        auto *text = new QVBoxLayout;
        text->setSpacing(1);
        text->addStretch();
        text->addWidget(name);
        text->addWidget(place.by);
        text->addWidget(place.score);
        text->addStretch();
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(8, 8, Padding, 8);
        layout->setSpacing(Padding);
        layout->addWidget(number);
        layout->addWidget(place.picture);
        layout->addLayout(text, 1);
        layout->addWidget(elo);
        layout->addWidget(place.add);
        m_ranking->addWidget(row);
        m_places.append(place);

        const bool pictured = map.value("picture").toBool();
        const ImportRequest request{.kind = "map", .name = name->text(), .urls = {mapUrl(place.id, "map")}, .sha256 = map.value("sha256").toString()};
        connect(place.add, &QPushButton::clicked, this, [this, request, pictured, id = place.id]() {
            emit importRequested(request, pictured ? mapUrl(id, "picture") : QUrl());
        });
        if (pictured) loadPicture(place.id);
    }
    updateTexts();
    arrange();
}

void EventBallot::loadPicture(int id)
{
    if (m_pictures.contains(id)) return;
    QNetworkRequest request{mapUrl(id, "picture")};
    request.setTransferTimeout(Timeout);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id]() {
        reply->deleteLater();
        QPixmap image;
        if (statusOf(reply) != Found || reply->bytesAvailable() > MaxPicture || !image.loadFromData(reply->readAll())) return;
        m_pictures.insert(id, image);
        arrange();
    });
}

void EventBallot::play(int id)
{
    const QJsonObject map = mapOf(id);
    if (m_playing != 0 || map.isEmpty() || m_contest.isEmpty()) return;
    const QString plugin = map.value("plugin").toString();
    m_problem.clear();
    updateTexts();
    emit playRequested({
        .id = id,
        .contest = m_contest,
        .name = map.value("name").toString(),
        .file = mapUrl(id, "map"),
        .sha256 = map.value("sha256").toString(),
        .plugin = plugin.isEmpty() ? QUrl() : mapUrl(id, "plugin"),
        .pluginSha256 = plugin,
        .server = map.value("server").toString(),
        .world = map.value("world").toInt(),
    });
}

void EventBallot::follow(EventGame *game)
{
    const int id = game->map();
    m_playing = id;
    auto last = std::make_shared<QElapsedTimer>();
    connect(game, &EventGame::stage, this, [this](const QString &text) {
        m_stage = text;
        updateTexts();
    });
    connect(game, &EventGame::playing, this, [this, id, last]() {
        if (last->isValid() && last->elapsed() < BeatEvery) return;
        last->start();
        send("/event/play?map=" + QString::number(id), false);
    });
    connect(game, &EventGame::finished, this, [this, id](const QString &error) {
        m_playing = 0;
        m_stage.clear();
        m_problem = error;
        const auto side = std::find_if(m_side.cbegin(), m_side.cend(), [id](const Side &one) { return one.id == id; });
        if (error.isEmpty() && side != m_side.cend() && !side->played)
            m_problem = tr("Play %1 a little longer, a minute in the map is enough.").arg(side->name->text());
        loadPair();
        updateTexts();
    });
    updateTexts();
}

void EventBallot::drawPicture(QLabel *label, int id, const QSize &size)
{
    const qreal ratio = devicePixelRatioF();
    const QPixmap image = m_pictures.value(id);
    QPixmap shown = image.isNull() ? TileGrid::placeholder(size * ratio, palette().color(QPalette::Window)) : TileGrid::cover(image, size * ratio);
    shown.setDevicePixelRatio(ratio);
    label->setPixmap(shown);
}

void EventBallot::arrange()
{
    const bool beside = width() >= 2 * MinSide + Gap;
    m_sides->setDirection(beside ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    const int inner = (beside ? (width() - Gap) / 2 : width()) - 2;
    const QSize picture(inner, inner * PictureRatio.height() / PictureRatio.width());
    for (const Side &side : std::as_const(m_side)) {
        side.picture->setFixedHeight(picture.height());
        drawPicture(side.picture, side.id, picture);
        side.about->setVisible(!side.about->text().isEmpty());
        const int limit = side.about->fontMetrics().lineSpacing() * AboutLines;
        const bool longer = side.about->heightForWidth(inner - 2 * Padding) > limit + 2;
        side.more->setVisible(longer);
        side.about->setMaximumHeight(longer && !side.more->isChecked() ? limit : QWIDGETSIZE_MAX);
    }
    for (const Place &place : std::as_const(m_places)) drawPicture(place.picture, place.id, RowPicture);
}

void EventBallot::updateTexts()
{
    const bool signedIn = !Account::name().isEmpty();
    const bool pair = m_open && signedIn && m_dealt && m_side.first().id != 0;
    const bool ready = m_side.first().played && m_side.last().played;
    const bool busy = m_playing != 0 || m_sending;
    m_theme->setText(tr("Theme: %1. Pick the map that fits it better.").arg(m_themeName));
    m_theme->setVisible(m_open && !m_themeName.isEmpty());
    m_intro->setText(m_open ? tr("You get two maps. Play both, then pick the better one and get the next pair. "
                                 "The ranking shows up here after voting ends and the votes are checked.")
                            : tr("The ranking comes from pairs: players played two maps and picked the better one."));
    m_intro->setVisible(m_open || !m_places.isEmpty());
    QString note = m_problem;
    if (m_failed) note = tr("Could not load the maps. Check your internet connection and open this tab again.");
    else if (m_open && signedIn && m_needsEmail) note = tr("New accounts need an email to vote, so nobody votes from many accounts. Add it on the account page, then open this tab again.");
    else if (!m_open && !m_maps.isEmpty() && !m_results) note = tr("Voting is over. We are checking the votes, the ranking shows up here soon.");
    else if (m_open && signedIn && m_dealt && !pair) note = tr("You have compared all the maps. Thank you!");
    else if (m_open ? signedIn && !m_dealt : m_places.isEmpty()) note = tr("Loading maps...");
    m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
    m_begin->setText(m_needsEmail ? tr("Open the account page") : tr("Start voting"));
    m_begin->setVisible(m_open && (!signedIn || m_needsEmail));
    m_pair->setVisible(pair);
    m_count->setText(m_judged > 0 ? tr("Pairs compared: %1").arg(m_judged) : QString());
    m_skip->setText(tr("Skip this pair (%1 left)").arg(m_skips));
    m_skip->setToolTip(tr("For a map that does not work"));
    m_skip->setVisible(m_skips > 0);
    m_skip->setEnabled(!busy);

    for (const Side &side : std::as_const(m_side)) {
        const QJsonObject map = mapOf(side.id);
        const bool shared = !map.value("server").toString().isEmpty();
        QStringList notes;
        if (shared) notes << (side.here > 0 ? tr("For several players, %n playing now", nullptr, side.here) : tr("For several players"));
        if (!map.value("plugin").toString().isEmpty()) notes << tr("Starts together with its plugin");
        side.note->setText(notes.join('\n'));
        side.note->setVisible(!notes.isEmpty());
        side.more->setText(side.more->isChecked() ? tr("Show less") : tr("Show more"));
        side.play->setText(m_playing == side.id && side.id != 0 ? (m_stage.isEmpty() ? tr("Starting...") : m_stage) : side.played ? tr("Played, play again") : tr("Play"));
        side.play->setIcon(side.played ? QIcon(":/check.svg") : QIcon());
        side.play->setEnabled(!busy);
        setPrimary(side.play, !side.played);
        side.choose->setText(tr("This one is better"));
        side.choose->setToolTip(ready ? QString() : tr("Play both maps first"));
        side.choose->setEnabled(ready && !busy);
        setPrimary(side.choose, ready);
    }
    for (int i = 0; i < m_places.size(); ++i) {
        const QJsonObject map = m_maps.at(i).toObject();
        m_places.at(i).by->setText(tr("by %1").arg(map.value("author").toString()));
        m_places.at(i).score->setText(tr("Won %1 of %2").arg(map.value("won").toInt()).arg(map.value("duels").toInt()));
        m_places.at(i).add->setText(tr("Add to worlds"));
    }
}

void EventBallot::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    arrange();
}

void EventBallot::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) updateTexts();
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) arrange();
}
