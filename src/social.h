#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

struct Friend
{
    qint64 id = 0;
    QString name;
    QString status;
    QString kind;
    QString title;
    QString address;
    qint64 chat = 0;
    int unread = 0;
    qint64 revision = 0;
    QString picture;

    bool online() const { return status == "online" || status == "away"; }
};

struct Person
{
    qint64 id = 0;
    QString name;
    QString picture;
};

struct FriendRequest
{
    qint64 id = 0;
    QString name;
    bool incoming = false;
};

struct FriendHint
{
    qint64 id = 0;
    QString name;
    QString server;
};

struct Crew
{
    qint64 chat = 0;
    QString name;
    qint64 owner = 0;
    QString place;
    QString placeTitle;
    QList<Person> members;
    int unread = 0;
    qint64 revision = 0;
};

class Social : public QObject
{
    Q_OBJECT

public:
    using Done = std::function<void(bool ok, const QJsonObject &body, const QString &error)>;

    explicit Social(QObject *parent = nullptr);

    bool available() const { return m_available; }
    bool connected() const { return m_connected; }
    qint64 id() const { return m_id; }
    QString status() const;
    void setStatus(const QString &status);
    void setActivity(const QString &kind, const QString &title, const QString &address);

    const QList<Friend> &friends() const { return m_friends; }
    const QList<FriendRequest> &requests() const { return m_requests; }
    const QList<FriendHint> &hints() const { return m_hints; }
    const QList<Crew> &crews() const { return m_crews; }
    const QList<Person> &blocked() const { return m_blocked; }
    const Friend *friendOf(qint64 id) const;
    const Friend *friendIn(qint64 chat) const;
    const Crew *crewIn(qint64 chat) const;

    static constexpr int PictureSize = 96;
    bool hasPicture() const { return !m_picture.isEmpty(); }
    void setPicture(const QImage &picture, Done done);
    QPixmap faceOf(qint64 account);
    QList<QPixmap> facesOf(const Crew &crew);

    void call(const QString &action, const QJsonObject &body, Done done = {});

signals:
    void changed();
    void wrote(qint64 chat);
    void startedPlaying(qint64 friendId);

private:
    void restart();
    void wait();
    void take(const QJsonObject &state);
    void clear();
    QString pictureOf(qint64 account) const;
    QPixmap plainHead(qint64 account) const;

    QNetworkAccessManager *m_net;
    QTimer *m_timer;
    QPointer<QNetworkReply> m_waiting;
    QJsonObject m_activity;
    QList<Friend> m_friends;
    QList<FriendRequest> m_requests;
    QList<FriendHint> m_hints;
    QList<Crew> m_crews;
    QList<Person> m_blocked;
    QHash<qint64, qint64> m_announced;
    QHash<QString, QPixmap> m_faces;
    QList<QPixmap> m_heads;
    QSet<QString> m_asked;
    QString m_picture;
    qint64 m_id = 0;
    qint64 m_version = 0;
    int m_delay = 0;
    bool m_available = false;
    bool m_connected = false;
    bool m_loaded = false;
};
