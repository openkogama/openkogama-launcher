#ifndef ADMINTABS_H
#define ADMINTABS_H

#include <QObject>
#include <QUrlQuery>
#include <functional>

class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QWidget;

class AdminTabs : public QObject
{
    Q_OBJECT

public:
    AdminTabs(QTabWidget *tabs, QLabel *status);

private:
    QWidget *playersPage(QWidget *parent);
    QWidget *bansPage(QWidget *parent);
    QWidget *adminsPage(QWidget *parent);
    void loadPlayers();
    void loadBans();
    void kick();
    void ban();
    void unban();
    void addAdmin();
    void removeAdmin();
    void showAdmins(const QStringList &admins);
    void saveAdmins(const QStringList &admins);
    void post(const QString &path, const QUrlQuery &query, const std::function<void(bool)> &done);
    void updateButtons();
    void showProblem(const QString &text);

    QNetworkAccessManager *m_net;
    QTreeWidget *m_players;
    QTreeWidget *m_bans;
    QTreeWidget *m_admins;
    QLineEdit *m_address;
    QPushButton *m_kick;
    QPushButton *m_ban;
    QPushButton *m_unban;
    QPushButton *m_add;
    QPushButton *m_remove;
    QLabel *m_status;
};

#endif // ADMINTABS_H
