#include "social.h"
#include "account.h"
#include "settings.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <algorithm>

namespace {

constexpr int WaitTimeout = 40000;
constexpr int CallTimeout = 10000;
constexpr int FirstRetry = 3000;
constexpr int LastRetry = 60000;
constexpr int MissingRetry = 600000;
constexpr int PresenceDelay = 300;
constexpr int Ok = 200;
constexpr int Unauthorized = 401;
constexpr int Missing = 404;
constexpr qint64 AnnounceEvery = 10 * 60 * 1000;

const char *const Errors[] = {
    QT_TRANSLATE_NOOP("Social", "nobody has that name"),
    QT_TRANSLATE_NOOP("Social", "that is you"),
    QT_TRANSLATE_NOOP("Social", "you are friends already"),
    QT_TRANSLATE_NOOP("Social", "you asked already, wait for an answer"),
    QT_TRANSLATE_NOOP("Social", "your friend list is full"),
    QT_TRANSLATE_NOOP("Social", "too many requests wait for an answer"),
    QT_TRANSLATE_NOOP("Social", "that request is gone"),
    QT_TRANSLATE_NOOP("Social", "you can only write to friends"),
    QT_TRANSLATE_NOOP("Social", "you can only add friends"),
    QT_TRANSLATE_NOOP("Social", "slow down a bit"),
    QT_TRANSLATE_NOOP("Social", "that chat is gone"),
    QT_TRANSLATE_NOOP("Social", "a crew has at most 10 players"),
    QT_TRANSLATE_NOOP("Social", "that player cannot join this crew"),
    QT_TRANSLATE_NOOP("Social", "that player is in too many crews"),
    QT_TRANSLATE_NOOP("Social", "you are in too many crews"),
    QT_TRANSLATE_NOOP("Social", "only the crew's owner can do that"),
    QT_TRANSLATE_NOOP("Social", "too many tries, wait a bit"),
    QT_TRANSLATE_NOOP("Social", "that picture is not allowed"),
    QT_TRANSLATE_NOOP("Social", "pictures cannot be checked right now, try again later"),
};

QJsonObject translated(QJsonObject body)
{
    const QString error = body.value("error").toString();
    for (const char *known : Errors)
        if (error == QLatin1String(known)) body.insert("error", QCoreApplication::translate("Social", known));
    return body;
}

int statusOf(const QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

qint64 number(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toInteger();
}

QString text(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toString();
}

}

Social::Social(QObject *parent)
    : QObject(parent)
    , m_net(new QNetworkAccessManager(this))
    , m_timer(new QTimer(this))
{
    const QPixmap heads(":/heads.png");
    for (int left = 0; left < heads.width(); left += heads.height()) m_heads.append(heads.copy(left, 0, heads.height(), heads.height()));
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &Social::wait);
    connect(Account::events(), &AccountEvents::changed, this, [this]() {
        clear();
        restart();
        emit changed();
    });
    restart();
}

QString Social::status() const
{
    return Settings::socialStatus();
}

void Social::setStatus(const QString &status)
{
    if (status == Settings::socialStatus()) return;
    Settings::setSocialStatus(status);
    restart();
    emit changed();
}

void Social::setActivity(const QString &kind, const QString &title, const QString &address)
{
    QJsonObject activity;
    if (!kind.isEmpty()) activity = {{"kind", kind}, {"title", title}, {"address", address}};
    if (activity == m_activity) return;
    m_activity = activity;
    restart();
}

const Friend *Social::friendOf(qint64 id) const
{
    const auto found = std::find_if(m_friends.cbegin(), m_friends.cend(), [id](const Friend &f) { return f.id == id; });
    return found == m_friends.cend() ? nullptr : &*found;
}

const Friend *Social::friendIn(qint64 chat) const
{
    const auto found = std::find_if(m_friends.cbegin(), m_friends.cend(), [chat](const Friend &f) { return chat && f.chat == chat; });
    return found == m_friends.cend() ? nullptr : &*found;
}

const Crew *Social::crewIn(qint64 chat) const
{
    const auto found = std::find_if(m_crews.cbegin(), m_crews.cend(), [chat](const Crew &c) { return c.chat == chat; });
    return found == m_crews.cend() ? nullptr : &*found;
}

void Social::call(const QString &action, const QJsonObject &body, Done done)
{
    QNetworkRequest request(QUrl(Settings::accountsUrl() + "/social/" + action));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(CallTimeout);
    QJsonObject signedBody = body;
    signedBody.insert("token", Account::session());
    QNetworkReply *reply = m_net->post(request, QJsonDocument(signedBody).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, done]() {
        reply->deleteLater();
        const Account::Reply answer{statusOf(reply), translated(QJsonDocument::fromJson(reply->readAll()).object())};
        if (answer.status == Unauthorized) Account::expired();
        if (done) done(answer.ok(), answer.body, answer.ok() ? QString() : answer.error());
    });
}

void Social::setPicture(const QImage &picture, Done done)
{
    QJsonObject body;
    if (!picture.isNull()) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        picture.save(&buffer, "PNG", 0);
        body.insert("png", QString::fromLatin1(png.toBase64()));
    }
    call("picture", body, [this, picture, done](bool ok, const QJsonObject &answer, const QString &error) {
        if (ok) {
            m_picture = text(answer, "picture");
            if (!m_picture.isEmpty()) m_faces.insert(m_picture, QPixmap::fromImage(picture));
            emit changed();
        }
        if (done) done(ok, answer, error);
    });
}

QString Social::pictureOf(qint64 account) const
{
    if (account == m_id) return m_picture;
    if (const Friend *person = friendOf(account)) return person->picture;
    for (const Crew &crew : m_crews)
        for (const Person &member : crew.members)
            if (member.id == account) return member.picture;
    return {};
}

QPixmap Social::plainHead(qint64 account) const
{
    return m_heads.at(qAbs(account) % m_heads.size());
}

QPixmap Social::faceOf(qint64 account)
{
    const QString hash = pictureOf(account);
    if (hash.isEmpty()) return plainHead(account);
    if (const auto known = m_faces.constFind(hash); known != m_faces.cend()) return *known;
    if (m_asked.contains(hash)) return plainHead(account);
    m_asked.insert(hash);
    call("picture/get", {{"hash", hash}}, [this, hash](bool ok, const QJsonObject &answer, const QString &) {
        QPixmap face;
        if (!ok || !face.loadFromData(QByteArray::fromBase64(text(answer, "png").toLatin1()), "PNG")) return;
        m_faces.insert(hash, face);
        emit changed();
    });
    return plainHead(account);
}

QList<QPixmap> Social::facesOf(const Crew &crew)
{
    QList<QPixmap> faces;
    for (const Person &member : crew.members)
        if (member.id != m_id && faces.size() < 2) faces.append(faceOf(member.id));
    return faces.isEmpty() ? QList<QPixmap>{faceOf(m_id)} : faces;
}

void Social::restart()
{
    if (QNetworkReply *waiting = m_waiting) {
        m_waiting = nullptr;
        waiting->disconnect(this);
        waiting->abort();
        waiting->deleteLater();
    }
    m_delay = 0;
    m_version = 0;
    m_timer->start(PresenceDelay);
}

void Social::wait()
{
    const QString session = Account::session();
    QJsonObject body{{"token", session}, {"status", status()}};
    if (!m_activity.isEmpty()) body.insert("activity", m_activity);
    if (m_version) body.insert("version", m_version);
    QNetworkRequest request(QUrl(Settings::accountsUrl() + "/social/wait"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(WaitTimeout);
    QNetworkReply *reply = m_net->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_waiting = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, session]() {
        reply->deleteLater();
        m_waiting = nullptr;
        const int status = statusOf(reply);
        if (status == Unauthorized) {
            m_available = true;
            if (session.isEmpty()) emit changed();
            else Account::expired();
            return;
        }
        if (status == Ok) {
            m_delay = 0;
            take(QJsonDocument::fromJson(reply->readAll()).object());
            m_timer->start(0);
            return;
        }
        m_version = 0;
        const bool wasAvailable = m_available, wasConnected = m_connected;
        m_connected = false;
        if (status == Missing) m_available = false;
        m_delay = status == Missing ? MissingRetry : std::clamp(m_delay * 2, FirstRetry, LastRetry);
        m_timer->start(m_delay);
        if (wasConnected || wasAvailable != m_available) emit changed();
    });
}

void Social::clear()
{
    m_friends.clear();
    m_requests.clear();
    m_hints.clear();
    m_crews.clear();
    m_blocked.clear();
    m_announced.clear();
    m_asked.clear();
    m_picture.clear();
    m_id = 0;
    m_connected = false;
    m_loaded = false;
}

void Social::take(const QJsonObject &state)
{
    QHash<qint64, int> unread;
    QHash<qint64, QString> places;
    for (const Friend &person : std::as_const(m_friends)) {
        unread.insert(person.chat, person.unread);
        places.insert(person.id, person.address);
    }
    for (const Crew &crew : std::as_const(m_crews)) unread.insert(crew.chat, crew.unread);

    m_version = number(state, "version");
    m_id = number(state, "id");
    m_picture = text(state, "picture");
    m_friends.clear();
    for (const QJsonValue &value : state.value("friends").toArray()) {
        const QJsonObject entry = value.toObject();
        const QJsonObject activity = entry.value("activity").toObject();
        m_friends.append({number(entry, "id"), text(entry, "name"), text(entry, "status"), text(activity, "kind"), text(activity, "title"),
            GameServer::addressOf(text(activity, "address")), number(entry, "chat"), int(number(entry, "unread")), number(entry, "revision"), text(entry, "picture")});
    }
    std::stable_sort(m_friends.begin(), m_friends.end(), [](const Friend &a, const Friend &b) { return a.online() && !b.online(); });
    m_requests.clear();
    for (const QJsonValue &value : state.value("requests").toArray()) {
        const QJsonObject entry = value.toObject();
        m_requests.append({number(entry, "id"), text(entry, "name"), entry.value("incoming").toBool()});
    }
    m_hints.clear();
    for (const QJsonValue &value : state.value("hints").toArray()) {
        const QJsonObject entry = value.toObject();
        m_hints.append({number(entry, "id"), text(entry, "name"), text(entry, "server")});
    }
    m_blocked.clear();
    for (const QJsonValue &value : state.value("blocked").toArray())
        m_blocked.append({number(value.toObject(), "id"), text(value.toObject(), "name"), {}});
    m_crews.clear();
    for (const QJsonValue &value : state.value("crews").toArray()) {
        const QJsonObject entry = value.toObject();
        Crew crew{number(entry, "chat"), text(entry, "name"), number(entry, "owner"), GameServer::addressOf(text(entry, "place")),
            text(entry, "placeTitle"), {}, int(number(entry, "unread")), number(entry, "revision")};
        for (const QJsonValue &member : entry.value("members").toArray())
            crew.members.append({number(member.toObject(), "id"), text(member.toObject(), "name"), text(member.toObject(), "picture")});
        m_crews.append(crew);
    }
    const bool first = !m_loaded;
    m_available = m_connected = m_loaded = true;
    emit changed();

    QList<qint64> written;
    for (const Friend &person : std::as_const(m_friends))
        if (person.unread > unread.value(person.chat)) written.append(person.chat);
    for (const Crew &crew : std::as_const(m_crews))
        if (crew.unread > unread.value(crew.chat)) written.append(crew.chat);
    for (const qint64 chat : std::as_const(written)) emit wrote(chat);
    if (first) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<qint64> playing;
    for (const Friend &person : std::as_const(m_friends)) {
        if (person.address.isEmpty() || !places.contains(person.id) || places.value(person.id) == person.address) continue;
        if (now - m_announced.value(person.id) < AnnounceEvery) continue;
        m_announced.insert(person.id, now);
        playing.append(person.id);
    }
    for (const qint64 friendId : std::as_const(playing)) emit startedPlaying(friendId);
}
