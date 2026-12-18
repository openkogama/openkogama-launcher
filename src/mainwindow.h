#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QModelIndex>
#include <QEvent>
#include <QObject>
#include <functional>
#include <QPointer>
#include <QSet>
#include <QUrl>

class WorldsDialog;
class LaunchDialog;
class ChatDock;
class FriendsPanel;
class QSystemTrayIcon;
class Social;
class ShareBar;
class DownloadManager;
class DownloadsPopup;
class QAction;
class QFrame;
class QNetworkAccessManager;
class QPushButton;
class ServersPage;
class ArchivePage;
class EventPage;
struct EventMap;
class VersionPrompt;
class QDialog;
class QProcess;
struct ImportRequest;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();
    void openLink(const QString &link);
    void checkForUpdates();
    void skipStartupLaunch();

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onInstallTriggered();
    void onDiscordTriggered();
    void onLaunchTriggered();
    void showInstanceMenu(const QPoint &pos);
    void renameInstance();
    void onInstanceRenamed(QStandardItem *item);
    void duplicateInstance();
    void showInstanceFolder();
    void deleteInstance();

private:
    void retranslate();
    void placeTabStrip();
    void fitStyle();
    void addSocial();
    void placeSocial();
    QString inviteAddress(QString *title) const;
    void joinFriend(const QString &address, const QString &title);
    void shareWithFriend(const ImportRequest &request);
    void notify(const QString &title, const QString &text);
    void loadInstances(const QString &selectPath = {});
    void updateInstanceActions();
    void filterInstances();
    void updatePlayPage();
    void showAvatarsOrInventory();
    void openVersion(const QModelIndex &index);
    void onVersionChanged();
    void fetchVersions(std::function<void()> done = nullptr);
    bool launchInstance(const QString &path);
    bool prepareInstance(const QString &path, QString *executable);
    void joinServer(const QString &address);
    void joinCode(const QString &address);
    void playEventMap(const EventMap &map);
    void openImport(const ImportRequest &request, bool confirm = true, const QUrl &thumbnailUrl = {});
    bool offerMapClient(const QString &published, const QString &mapName, bool explicitRequest, bool *cancelled = nullptr);
    void updateDownloadsButton();
    void offerVersion(const QStringList &clients, const QString &title, std::function<void()> then);
    void updateHostVersion();
    void editServerSettings();
    void waitForServerToStop(int attempts);
    bool hasRemoteGames() const;
    bool startLocalServer(const QString &version, QProcess **server);
    void startInBackground();
    void started(int result);

    Ui::MainWindow *ui;
    QStandardItemModel *instances;
    QByteArray m_versionsJson;
    QString m_versionsError;

    QPointer<WorldsDialog> m_worlds;
    ShareBar *m_share;
    DownloadManager *m_downloads = nullptr;
    DownloadsPopup *m_downloadsPopup = nullptr;
    QPushButton *m_downloadsButton = nullptr;
    QAction *m_updates = nullptr;
    QAction *m_guide = nullptr;
    QAction *m_terms = nullptr;
    QAction *m_privacy = nullptr;
    QAction *m_about = nullptr;
    QAction *m_serverSettings = nullptr;
    QAction *m_versions = nullptr;
    QDialog *m_versionsWindow = nullptr;
    VersionPrompt *m_avatarsPrompt;
    VersionPrompt *m_inventoryPrompt;
    QNetworkAccessManager *m_net = nullptr;
    ServersPage *m_servers;
    ArchivePage *m_archive;
    EventPage *m_event;
    QFrame *m_tabStrip;
    Social *m_social = nullptr;
    FriendsPanel *m_friends = nullptr;
    ChatDock *m_chats = nullptr;
    QAction *m_showFriends = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    QList<QPointer<QProcess>> m_remoteClients;
    QPointer<QProcess> m_hostClient;
    QString m_activePath;
    bool m_installing = false;
    bool m_localReady = false;
    LaunchDialog *m_starting = nullptr;
    QWidget *m_startingPage = nullptr;
    QPointer<QProcess> m_startedServer;
    bool m_autoLaunch = true;
    QSet<QString> m_checkedVersions;
    QSet<int> m_skippedClientYears;
};

#endif // MAINWINDOW_H
