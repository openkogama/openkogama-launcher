#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;
class QProcess;
class QWidget;

struct EventMap
{
    int id = 0;
    QString contest;
    QString name;
    QUrl file;
    QString sha256;
    QUrl plugin;
    QString pluginSha256;
    QString server;
    int world = 0;
};

class EventGame : public QObject
{
    Q_OBJECT

public:
    EventGame(const EventMap &map, const QString &path, const QString &exe, QWidget *owner);
    ~EventGame() override;
    void start();
    int map() const { return m_map.id; }

signals:
    void stage(const QString &text);
    void launched(QProcess *client);
    void playing();
    void finished(const QString &error);

private:
    void download(const QUrl &url, const QString &sha256, const QString &file, const std::function<void()> &then);
    void addPlugin();
    void startServer();
    void waitForServer(int attempts);
    void addMap();
    void play(int world);
    void look();
    void stopServer();
    void finish(const QString &error = {});
    void then(QNetworkReply *reply, const std::function<void(QNetworkReply *)> &done);

    EventMap m_map;
    QString m_path;
    QString m_exe;
    QString m_folder;
    QString m_url;
    QPointer<QWidget> m_owner;
    QNetworkAccessManager *m_net;
    QPointer<QProcess> m_server;
    QPointer<QProcess> m_client;
    QTimer m_look;
    bool m_finished = false;
};
