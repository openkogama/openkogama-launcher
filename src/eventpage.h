#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QWidget>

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

signals:
    void availableChanged(bool available);

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void retranslate();
    void present(const QJsonObject &event);
    void updateDeadline();
    bool open() const;
    void sendEntry();

    QNetworkAccessManager *m_net;
    QLabel *m_title;
    QLabel *m_deadline;
    QLabel *m_text;
    QPushButton *m_send;
    QPushButton *m_thread;
    QJsonObject m_event;
    QDateTime m_ends;
    bool m_available = false;
};
