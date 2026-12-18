#pragma once

#include <QFrame>
#include <QJsonArray>
#include <QStringList>
#include <functional>

class ChatInput;
class EmotePicker;
class FriendsPanel;
class QLabel;
class QPushButton;
class QTextBrowser;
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

    ChatWindow(qint64 chat, Social *social, FriendsPanel *friends, std::function<Place(const QString &)> placeOf, QWidget *parent);
    qint64 chat() const { return m_chat; }
    QString title() const;
    void refresh();
    void blink(bool on);
    void write();
    bool watched() const;
    QPixmap face() const;

    void setLimit(int height);

signals:
    void resized();
    void closed();
    void minimized();
    void joinRequested(const QString &address, const QString &title);
    void importRequested(const ImportRequest &request);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void load(qint64 before = 0);
    void take(const QJsonObject &page, bool older);
    void render(bool keepPlace = false);
    void send();
    void suggest();
    void pickEmote(qint64 message);
    void placePicker();
    void insertEmote(const QString &emote);
    void react(qint64 message, const QString &emote);
    void showReactButton(const QPoint &point);
    QString reactionsOf(const QJsonObject &message) const;
    void follow(const QString &link);
    void report(qint64 message);
    void showMenu(const QPoint &point);
    void showChatMenu();
    void showError(const QString &error);
    void fit();
    void showNew();
    void markSeen();
    bool isNew(const QJsonObject &message, qint64 after) const;
    QString body(const QJsonObject &message) const;
    QString card(const QString &intro, const QString &content) const;
    QJsonObject messageAt(const QPoint &point) const;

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
    int m_limit = 0;
    bool m_restyling = false;
    bool m_more = false;
    bool m_loading = false;
    bool m_again = false;
    QFrame *m_header;
    QLabel *m_avatar;
    QLabel *m_name;
    QToolButton *m_menu;
    QToolButton *m_minimize;
    QToolButton *m_close;
    QPushButton *m_join;
    QTextBrowser *m_view;
    QLabel *m_error;
    QToolButton *m_emote;
    QToolButton *m_react;
    EmotePicker *m_picker;
    qint64 m_reactTo = 0;
    qint64 m_hovered = 0;
    bool m_suggesting = false;
    ChatInput *m_input = nullptr;
};
