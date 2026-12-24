#pragma once

#include "eventgame.h"
#include "links.h"

#include <QDateTime>
#include <QJsonObject>
#include <QWidget>

class EventBallot;
class QLabel;
class QNetworkAccessManager;
class QPushButton;
class QShowEvent;

class EventPage : public QWidget
{
    Q_OBJECT

public:
    explicit EventPage(QWidget *parent = nullptr);
    void load();
    void follow(EventGame *game);

signals:
    void availableChanged(bool available);
    void importRequested(const ImportRequest &request, const QUrl &thumbnailUrl);
    void playRequested(const EventMap &map);

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void retranslate();
    void present(const QJsonObject &event);
    void updateDeadline();
    bool open() const;
    bool voting() const;
    void askSignIn(const QString &title, const QString &text);
    void sendEntry();

    QNetworkAccessManager *m_net;
    QLabel *m_title;
    QLabel *m_deadline;
    QLabel *m_text;
    QPushButton *m_send;
    QPushButton *m_thread;
    EventBallot *m_ballot;
    QJsonObject m_event;
    QDateTime m_ends;
    QDateTime m_votingEnds;
    bool m_available = false;
};
