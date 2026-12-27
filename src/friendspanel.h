#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <utility>

class QHBoxLayout;
class QLabel;
class QMenu;
class QPixmap;
class QPushButton;
class QScrollArea;
class QTabBar;
class QToolButton;
class QVBoxLayout;
class PersonRow;
class Social;
struct Crew;
struct Friend;

class FriendsPanel : public QWidget
{
    Q_OBJECT

public:
    struct Place
    {
        QString address;
        QString title;
        int players = 0;

        bool operator==(const Place &other) const { return address == other.address && title == other.title && players == other.players; }
    };

    static constexpr int Wide = 184;
    static constexpr int Narrow = 52;
    static constexpr int BarHeight = 49;

    explicit FriendsPanel(Social *social, QWidget *parent = nullptr);
    void setNarrow(bool narrow, bool foldable);
    void setOpenChats(const QList<qint64> &chats);
    void setHeadReady(std::function<bool()> ready) { m_headReady = std::move(ready); }
    void setPicture(const QImage &picture);
    void setPictureOf(std::function<QPixmap(const QString &)> pictureOf) { m_pictureOf = std::move(pictureOf); }
    void setPlaces(const QList<Place> &places);
    bool needsPlaces() const;
    void rebuildSoon() { m_later.start(); }
    static QString lineOf(const Friend &person);
    static QString lineOf(const Crew &crew);
    void setInvite(std::function<QString(QString *)> invite) { m_invite = std::move(invite); }
    void fillFriendMenu(QMenu *menu, qint64 friendId, bool inChat = false);
    void fillCrewMenu(QMenu *menu, qint64 chat);
    void share(qint64 friendId, qint64 chat, const QString &name, const QString &link);

signals:
    void foldRequested();
    void headRequested();
    void chatRequested(qint64 chat);
    void joinRequested(const QString &address, const QString &title);
    void placeRequested(const QString &address);

protected:
    void changeEvent(QEvent *event) override;

private:
    void rebuild();
    void fill();
    bool read(qint64 chat) const;
    void addGroup(const QString &name, int count);
    void openChat(qint64 friendId);
    void withChat(qint64 friendId, std::function<void(qint64)> then);
    void addFriend();
    void newCrew();
    void fillMenu();
    void addMute(QMenu *menu, const QString &key);
    void perform(const QString &action, const QJsonObject &body);
    void sendInvite(qint64 chat);

    Social *m_social;
    QMenu *m_menu;
    QWidget *m_bar;
    QVBoxLayout *m_me;
    QHBoxLayout *m_head;
    QTabBar *m_title;
    QToolButton *m_add;
    QToolButton *m_fold;
    QScrollArea *m_scroll;
    QWidget *m_list;
    QVBoxLayout *m_rows;
    QWidget *m_start;
    QLabel *m_note;
    QPushButton *m_signIn;
    std::function<QString(QString *)> m_invite;
    std::function<bool()> m_headReady;
    std::function<QPixmap(const QString &)> m_pictureOf;
    QList<Place> m_places;
    QHash<qint64, PersonRow *> m_chatRows;
    QList<qint64> m_openChats;
    QList<std::pair<QString, QJsonObject>> m_running;
    QTimer m_later;
    bool m_narrow = false;
    bool m_foldable = true;
};
