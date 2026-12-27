#pragma once

#include <QFrame>
#include <QJsonArray>
#include <QList>
#include <QPixmap>
#include <QStringList>
#include <functional>

class ChatInput;
class ChatView;
class CutLabel;
class EmotePicker;
class FriendsPanel;
class QLabel;
class QMenu;
class QToolButton;
class Social;
struct ImportRequest;

class ChatWindow : public QFrame
{
    Q_OBJECT

public:
    struct Place
    {
        QByteArray picture;
        int players = -1;
    };

    static constexpr int Width = 280;
    static constexpr int Height = 388;

    ChatWindow(qint64 chat, Social *social, FriendsPanel *friends, std::function<Place(const QString &)> placeOf, QWidget *parent);
    qint64 chat() const { return m_chat; }
    QString title() const;
    void refresh();
    void redraw();
    void blink(bool on);
    void write();
    bool watched() const;
    QList<QPixmap> faces() const;

    void setLimit(int height);

signals:
    void closed();
    void joinRequested(const QString &address, const QString &title);
    void importRequested(const ImportRequest &request);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void load(qint64 before = 0);
    void loadOlder();
    void take(const QJsonObject &page, bool older);
    void render(bool keepPlace = false);
    void send();
    void post(const QString &text);
    void suggest();
    void pickEmote(qint64 message);
    void placePicker();
    void insertEmote(const QString &emote);
    void react(qint64 message, const QString &emote);
    void showTools(const QPoint &point);
    QString reactionsOf(const QJsonObject &message) const;
    void follow(const QString &link);
    void report(qint64 message);
    void showMenu(const QPoint &point);
    void fillMessageMenu(QMenu *menu, const QJsonObject &message);
    void showChatMenu();
    void showError(const QString &error);
    void drawIcons();
    void showNew();
    void markSeen();
    bool isNew(const QJsonObject &message, qint64 after) const;
    QString intro() const;
    QString textOf(const QJsonObject &message) const;
    QString cardOf(const QJsonObject &message) const;
    QString inviteCard(const QString &name, const QString &address, const QString &id, bool mine) const;
    QString shareCard(const QString &name, const ImportRequest &request, const QString &id, bool mine) const;
    QJsonObject messageAt(const QPoint &point) const;
    QJsonObject messageOf(qint64 id) const;

    Social *m_social;
    FriendsPanel *m_friends;
    std::function<Place(const QString &)> m_placeOf;
    qint64 m_chat;
    qint64 m_revision = -1;
    qint64 m_seen = 0;
    qint64 m_newAfter = -1;
    bool m_jump = false;
    bool m_loaded = false;
    QJsonArray m_messages;
    QStringList m_sending;
    bool m_rendering = false;
    bool m_restyling = false;
    bool m_more = false;
    bool m_loading = false;
    bool m_again = false;
    QFrame *m_header;
    QLabel *m_avatar;
    CutLabel *m_name;
    QToolButton *m_menu;
    QToolButton *m_close;
    CutLabel *m_line;
    QToolButton *m_join;
    ChatView *m_view;
    QLabel *m_error;
    QToolButton *m_emote;
    QFrame *m_tools;
    QToolButton *m_react;
    QToolButton *m_options;
    EmotePicker *m_picker;
    qint64 m_reactTo = 0;
    qint64 m_hovered = 0;
    bool m_suggesting = false;
    ChatInput *m_input = nullptr;
};
