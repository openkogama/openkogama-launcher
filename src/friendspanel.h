#pragma once

#include <QWidget>
#include <functional>

class QLabel;
class QMenu;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;
class Social;

class FriendsPanel : public QWidget
{
    Q_OBJECT

public:
    static constexpr int Wide = 180;
    static constexpr int Narrow = 52;

    explicit FriendsPanel(Social *social, QWidget *parent = nullptr);
    void setNarrow(bool narrow, bool foldable);
    void setFoot(int height);
    int meHeight() const;
    void setHeadReady(std::function<bool()> ready) { m_headReady = std::move(ready); }
    void setPicture(const QImage &picture);
    void setInvite(std::function<QString(QString *)> invite) { m_invite = std::move(invite); }
    void fillFriendMenu(QMenu *menu, qint64 friendId);
    void fillCrewMenu(QMenu *menu, qint64 chat);
    void share(qint64 friendId, qint64 chat, const QString &name, const QString &link);

signals:
    void foldRequested();
    void headRequested();
    void chatRequested(qint64 chat);
    void joinRequested(const QString &address, const QString &title);

protected:
    void changeEvent(QEvent *event) override;

private:
    void rebuild();
    void openChat(qint64 friendId);
    void withChat(qint64 friendId, std::function<void(qint64)> then);
    void addFriend();
    void newCrew();
    void unblock();
    void fillMenu();
    void addMute(QMenu *menu, const QString &key);
    void perform(const QString &action, const QJsonObject &body);
    void sendInvite(qint64 chat);

    Social *m_social;
    QMenu *m_menu;
    QWidget *m_foot;
    QWidget *m_bar;
    QVBoxLayout *m_me;
    QToolButton *m_add;
    QToolButton *m_fold;
    QScrollArea *m_scroll;
    QWidget *m_list;
    QVBoxLayout *m_rows;
    QLabel *m_note;
    QPushButton *m_signIn;
    std::function<QString(QString *)> m_invite;
    std::function<bool()> m_headReady;
    bool m_narrow = false;
    bool m_foldable = true;
};
