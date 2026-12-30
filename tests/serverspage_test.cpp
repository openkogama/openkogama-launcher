#include "serverspage.h"
#include "archivebrowser.h"
#include "downloadmanager.h"
#include "installdialog.h"
#include "settings.h"
#include "tunnel.h"
#include "sharebar.h"
#include "serverconfigdialog.h"
#include "paths.h"
#include "gameruntime.h"
#include "gamelauncher.h"
#include "clientpatches.h"
#include "serverfeatures.h"
#include "centereddelegate.h"
#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QTabBar>
#include <QToolButton>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QShortcut>
#include <QSignalSpy>
#include <QPointer>
#include <QProcess>
#include <QtEndian>
#include <cstring>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QTranslator>
#include <QTreeView>
#include <QUrl>
#include <QUrlQuery>
#include <QtEndian>
#include <cstring>

class MockServer : public QTcpServer
{
public:
    QByteArray metadata = "{\"title\":\"A friend's server\",\"thumbnail\":\"/api/server/thumbnail\"}";
    QByteArray image;
    QByteArray list = "[]";
    int metadataStatus = 200;
    int imageStatus = 200;
    QStringList requests;
    QHash<QString, QByteArray> routes;

    MockServer()
    {
        listen(QHostAddress::LocalHost);
        QImage tile(8, 8, QImage::Format_RGB32);
        tile.fill(Qt::red);
        QBuffer buffer(&image);
        buffer.open(QIODevice::WriteOnly);
        tile.save(&buffer, "PNG");
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (hasPendingConnections()) {
                auto *socket = nextPendingConnection();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, data = QByteArray()]() mutable {
                    data += socket->readAll();
                    if (!data.contains("\r\n\r\n")) return;
                    const QString path = QString::fromLatin1(data.split(' ').value(1));
                    requests.append(path);
                    int status = path == "/api/server" ? metadataStatus : path == "/api/server/thumbnail" ? imageStatus : 404;
                    QByteArray body = path == "/api/server" ? metadata : path == "/api/server/thumbnail" ? image : QByteArray();
                    if (path == "/ping") { status = 200; body = "{}"; }
                    if (path == "/servers") { status = 200; body = list; }
                    if (routes.contains(path)) { status = 200; body = routes.value(path); }
                    socket->write("HTTP/1.1 " + QByteArray::number(status) + " Test\r\nContent-Length: "
                        + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                    data.clear();
                });
            }
        });
    }

    QString url() const { return "http://127.0.0.1:" + QString::number(serverPort()); }
};

static QString tile(const QListWidgetItem *item)
{
    return item->text() + "\n" + item->data(CenteredDelegate::SubtitleRole).toString();
}

class ServersPageTest : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setOrganizationName("OpenKogamaTests");
        QApplication::setApplicationName("Launcher-" + QString::number(QApplication::applicationPid()));
    }

    void init()
    {
        Settings::setPublicView(false);
        QSettings(Paths::data() + "/settings.ini", QSettings::IniFormat).setValue("launcher/serverList", "http://127.0.0.1:9");
    }

    void cleanup() { Settings::setServers({}); Settings::setCurrentServer({}); }

    void metadataJoinAndOfflineCache()
    {
        MockServer server;
        QVERIFY(server.isListening());
        Settings::setServers({{"My friend", server.url(), {}, {}}});
        QByteArray cached;
        {
            ServersPage page;
            auto *list = page.findChild<QListWidget *>("serversList");
            QVERIFY(list);
            QTRY_VERIFY(tile(list->item(0)).contains("Online"));
            QTRY_VERIFY(!Settings::servers().first().thumbnail.isEmpty());
            QCOMPARE(tile(list->item(0)), QString("A friend's server\nOnline"));
            QCOMPARE(server.requests, QStringList({"/api/server", "/api/server/thumbnail"}));
            cached = Settings::servers().first().thumbnail;
            QCOMPARE(QImage::fromData(cached).size(), QSize(400, 160));
            QSignalSpy joined(&page, &ServersPage::joinRequested);
            auto *join = page.findChild<QPushButton *>("joinServerButton");
            QVERIFY(!join->isEnabled());
            page.setCanJoin(true);
            join->click();
            QCOMPARE(joined.size(), 1);
            QCOMPARE(joined.first().first().toString(), server.url());
            server.close();
            emit page.findChild<QShortcut *>("refreshServersShortcut")->activated();
            QTRY_COMPARE(tile(list->item(0)), QString("A friend's server\nOffline"));
            QCOMPARE(Settings::servers().first().thumbnail, cached);
        }
        ServersPage reopened;
        auto *list = reopened.findChild<QListWidget *>("serversList");
        QTRY_COMPARE(tile(list->item(0)), QString("A friend's server\nOffline"));
        QCOMPARE(Settings::servers().first().thumbnail, cached);
    }

    void rejectsOversizedImageAndTruncatesTitle()
    {
        MockServer server;
        server.metadata = QJsonDocument(QJsonObject{{"title", QString(80, 'A')},
            {"thumbnail", "/api/server/thumbnail"}, {"worlds", "ignored"}}).toJson();
        server.image = QByteArray(2 * 1024 * 1024 + 1, 'X');
        Settings::setServers({{"Saved", server.url(), {}, {}}});
        ServersPage page;
        auto *list = page.findChild<QListWidget *>("serversList");
        QTRY_COMPARE(Settings::servers().first().title.size(), 40);
        QTRY_VERIFY(server.requests.contains("/api/server/thumbnail"));
        QTest::qWait(100);
        QVERIFY(Settings::servers().first().thumbnail.isEmpty());
        QCOMPARE(tile(list->item(0)), QString(40, 'A') + "\nOnline");
        QCOMPARE(server.requests.size(), 2);
    }

    void rejectsInvalidImagesAndExternalThumbnailURLs()
    {
        MockServer server;
        server.image = "not an image";
        Settings::setServers({{"Saved", server.url(), {}, {}}});
        ServersPage page;
        QTRY_VERIFY(server.requests.contains("/api/server/thumbnail"));
        QTest::qWait(100);
        QVERIFY(Settings::servers().first().thumbnail.isEmpty());
        server.requests.clear();
        server.metadata = "{\"title\":\"Safe\",\"thumbnail\":\"https://example.com/image.png\"}";
        emit page.findChild<QShortcut *>("refreshServersShortcut")->activated();
        QTRY_COMPARE(Settings::servers().first().title, QString("Safe"));
        QCOMPARE(server.requests, QStringList({"/api/server"}));
    }

    void oldServerUsesOnlyPingFallback()
    {
        MockServer server;
        server.metadataStatus = 404;
        Settings::setServers({{"Old server", server.url(), {}, {}}});
        ServersPage page;
        auto *list = page.findChild<QListWidget *>("serversList");
        QTRY_COMPARE(tile(list->item(0)), QString("Old server\nOnline"));
        QCOMPARE(server.requests, QStringList({"/api/server", "/ping"}));
    }

    void preservesUnicodeTitles()
    {
        MockServer server;
        server.metadata = QJsonDocument(QJsonObject{{"title", QString::fromUtf8("😀").repeated(45)}}).toJson();
        Settings::setServers({{"Saved", server.url(), {}, {}}});
        ServersPage page;
        QTRY_COMPARE(Settings::servers().first().title.toUcs4().size(), 40);
    }

    void publicListShowsAndSavesServers()
    {
        MockServer server;
        server.list = QJsonDocument(QJsonArray{
            QJsonObject{{"address", server.url()}, {"title", "Public one"}, {"clients", QJsonArray{"3.5.20"}}, {"players", 3}, {"thumbnail", true}},
            QJsonObject{{"address", "file:///etc/passwd"}, {"title", "Bad"}},
            QJsonObject{{"address", "p2p:abcdef"}, {"title", "Hosted"}, {"players", 1}},
        }).toJson();
        QSettings(Paths::data() + "/settings.ini", QSettings::IniFormat).setValue("launcher/serverList", server.url());
        Settings::setPublicView(true);
        {
            ServersPage page;
            auto *list = page.findChild<QListWidget *>("serversList");
            QTRY_COMPARE(list->count(), 2);
            QCOMPARE(tile(list->item(0)), QString::fromUtf8("Public one\n3 players · 3.5.20"));
            QCOMPARE(tile(list->item(1)), QString("Hosted\n1 player"));
            QVERIFY(page.isPublic(server.url()));
            QVERIFY(page.isPublic("p2p:ABCDEF"));
            QCOMPARE(page.clientsOf(server.url()), QStringList({"3.5.20"}));
            QTRY_VERIFY(!server.requests.filter("/thumbnail?address=").isEmpty());
            QTest::qWait(100);
            server.requests.clear();
            emit page.findChild<QShortcut *>("refreshServersShortcut")->activated();
            QTRY_VERIFY(!server.requests.filter("/thumbnail?address=").isEmpty());
            list->setCurrentRow(0);
            QAction *save = nullptr;
            for (QAction *action : page.findChild<QToolButton *>("moreServerButton")->menu()->actions())
                if (action->text() == "Save to my servers") save = action;
            QVERIFY(save && save->isVisible() && save->isEnabled());
            save->trigger();
            QCOMPARE(Settings::servers().size(), 1);
            QCOMPARE(Settings::servers().first().title, QString("Public one"));
            QCOMPARE(Settings::servers().first().clients, QStringList({"3.5.20"}));
            QVERIFY(!save->isEnabled());
            QObject game;
            page.reportPlaying(&game, server.url());
            QTRY_VERIFY(server.requests.contains("/playing"));
            page.findChild<QTabBar *>("serversViewTabs")->setCurrentIndex(1);
            QCOMPARE(list->count(), 1);
            QCOMPARE(list->item(0)->text(), QString("Public one"));
        }
        QVERIFY(!Settings::publicView());
        QSettings(Paths::data() + "/settings.ini", QSettings::IniFormat).remove("launcher/serverList");
    }

    void joinStartsGameWithServerSession()
    {
        QTemporaryDir instance;
        QVERIFY(instance.isValid());
        QFile meta(instance.filePath("instance.json"));
        QVERIFY(meta.open(QIODevice::WriteOnly));
        meta.write("{\"name\":\"Test\",\"version\":\"2015\",\"unityVersion\":\"5.2\"}");
        meta.close();
        QWidget owner;
        QPointer<QProcess> client = GameLauncher::start(instance.path(), QApplication::applicationFilePath(),
            "http://127.0.0.1:8080", "play", 0, &owner, &owner);
        QVERIFY(client);
        const QString capture = instance.filePath("launch-capture.json");
        QTRY_VERIFY(QFile::exists(capture));
        QFile result(capture);
        QVERIFY(result.open(QIODevice::ReadOnly));
        const QJsonObject launched = QJsonDocument::fromJson(result.readAll()).object();
        const QUrl session(launched.value("session").toString());
        const QUrlQuery query(session);
        QCOMPARE(session.toString(QUrl::RemoveQuery), QString("http://127.0.0.1:8080/session"));
        QCOMPARE(query.queryItemValue("mode"), QString("play"));
        QCOMPARE(query.queryItemValue("client"), QString("2015"));
        QCOMPARE(query.queryItemValue("unity"), QString("5.2"));
        QVERIFY(!query.queryItemValue("key").isEmpty());
        QCOMPARE(launched.value("cwd").toString(), instance.path());
        QTRY_VERIFY(!client || client->state() == QProcess::NotRunning);
    }

    void regamaStartsItsOwnWay()
    {
        QWidget owner;
        const auto launch = [&owner](const QByteArray &regama, const QByteArray &unity) {
            QTemporaryDir instance;
            QFile meta(instance.filePath("instance.json"));
            if (!meta.open(QIODevice::WriteOnly)) return QJsonObject();
            meta.write("{\"name\":\"Test\",\"version\":\"1.25.12.280\",\"regama\":\"" + regama + "\",\"unityVersion\":\"" + unity + "\"}");
            meta.close();
            QPointer<QProcess> client = GameLauncher::start(instance.path(), QApplication::applicationFilePath(),
                "http://127.0.0.1:8080", "play", 0, &owner, &owner);
            QFile capture(instance.filePath("launch-capture.json"));
            if (!QTest::qWaitFor([&]() { return capture.exists() && (!client || client->state() == QProcess::NotRunning); })) return QJsonObject();
            return capture.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(capture.readAll()).object() : QJsonObject();
        };
        for (const auto &[regama, unity] : {std::pair("0.0.15", "6000.4.10f1"), std::pair("0.0.1", "5.1.1f1")}) {
            const QJsonObject launched = launch(regama, unity);
            const QUrlQuery session(QUrl(launched.value("session").toString()));
            QVERIFY(!launched.value("prefixed").toBool(true));
            QCOMPARE(session.queryItemValue("client"), QString("1.25.12.280"));
            QCOMPARE(session.queryItemValue("transport"), QString("ws"));
            QCOMPARE(session.queryItemValue("platform"), QString("windows"));
            QCOMPARE(session.queryItemValue("regama"), QString(regama));
        }
    }

    void regamaNeedsServerThatSupportsIt()
    {
        MockServer server;
        server.routes["/api/server"] = "{\"title\":\"Older\",\"features\":[\"player\",\"content\"]}";
        QTemporaryDir instance;
        QFile meta(instance.filePath("instance.json"));
        QVERIFY(meta.open(QIODevice::WriteOnly));
        meta.write("{\"version\":\"1.25.12.280\",\"regama\":\"0.0.15\",\"unityVersion\":\"6000.4.10f1\"}");
        meta.close();
        QWidget owner;
        QString said;
        QTimer answer;
        connect(&answer, &QTimer::timeout, this, [&said]() {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                said = box->text();
                box->accept();
            }
        });
        answer.start(20);
        QVERIFY(!GameLauncher::start(instance.path(), QApplication::applicationFilePath(), server.url(), "play", 0, &owner, &owner));
        QVERIFY(said.contains("Regama 0.0.15"));
        QVERIFY(!QFile::exists(instance.filePath("launch-capture.json")));
    }

    void codeShowsHostedWorld()
    {
        QCOMPARE(Tunnel::normalize("abc-def"), QString("ABCDEF"));
        QCOMPARE(Tunnel::normalize(" ABC DEF "), QString("ABCDEF"));
        QVERIFY(Tunnel::normalize("ABCDE1").isEmpty());
        QVERIFY(Tunnel::normalize("ABCDEFG").isEmpty());
        QCOMPARE(Tunnel::display("ABCDEF"), QString("ABC-DEF"));
        const QString server = QApplication::applicationDirPath() + "/server";
        QVERIFY(QDir().mkpath(server));
        const QString binary = server + "/" + GameRuntime::serverExecutable();
        QFile::remove(binary);
        QVERIFY(QFile::copy(QApplication::applicationFilePath(), binary));
        Settings::setServers({{"Code ABC-DEF", "p2p:abc-def", {}, {}}});
        QCOMPARE(Settings::servers().first().address, QString("p2p:ABCDEF"));
        {
            ServersPage page;
            auto *list = page.findChild<QListWidget *>("serversList");
            QTRY_COMPARE(tile(list->item(0)), QString::fromUtf8("Fake world (Ann)\nOnline · 3.5.20"));
            QCOMPARE(Settings::servers().first().clients, QStringList({"3.5.20"}));
            QCOMPARE(page.findChild<QLabel *>("selectedServerAddress")->text(), QString("ABC-DEF"));
        }
        QDir(server).removeRecursively();
    }

    void hostingShowsCodeAndFriends()
    {
        const QString server = QApplication::applicationDirPath() + "/server";
        QVERIFY(QDir().mkpath(server));
        const QString binary = server + "/" + GameRuntime::serverExecutable();
        QFile::remove(binary);
        QVERIFY(QFile::copy(QApplication::applicationFilePath(), binary));
        {
            ShareBar bar;
            bar.share(4, "Fake world", "3.5.20");
            QVERIFY(!bar.isHidden());
            QTRY_COMPARE(bar.findChild<QLabel *>("shareCode")->text(), QString("Code ABC-DEF"));
            QTRY_COMPARE(bar.findChild<QLabel *>("shareInfo")->text(), QString("1 player joined"));
            QCOMPARE(bar.players(), 1);
            bar.findChild<QPushButton *>("shareStopButton")->click();
            QVERIFY(bar.isHidden());
            QCOMPARE(bar.players(), 0);
        }
        QDir(server).removeRecursively();
    }

    void serverSettingsCheckTheJson()
    {
        ServerConfigDialog dialog;
        auto *edit = dialog.findChild<QPlainTextEdit *>("serverConfigEdit");
        auto *error = dialog.findChild<QLabel *>("serverConfigError");
        auto *save = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save);
        edit->setPlainText("{\n  \"title\": ");
        save->click();
        QVERIFY(!error->isHidden());
        QVERIFY(error->text().startsWith("Line 2"));
        edit->setPlainText("{ \"httpPort\": 9000 }");
        save->click();
        QVERIFY(error->text().contains("httpPort"));
        edit->setPlainText("{ \"title\": \"Test\", \"clients\": [\"3.5.20\"] }");
        save->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(ServerConfigDialog::current().value("title").toString(), QString("Test"));
        ServerConfigDialog reopened;
        const QJsonObject shown = QJsonDocument::fromJson(reopened.findChild<QPlainTextEdit *>("serverConfigEdit")->toPlainText().toUtf8()).object();
        QCOMPARE(shown.value("title").toString(), QString("Test"));
        QVERIFY(shown.contains("public") && !shown.value("public").toBool());
        QVERIFY(QFile::remove(QDir(Paths::serverData()).filePath("server.json")));
    }

    void archiveMapsBrowseFilterAndImport()
    {
        MockServer server;
        server.routes["/maps/v1/latest.json"] = QByteArrayLiteral(
            "{\"format\":1,\"build\":\"test-1\",\"maps\":2,"
            "\"index\":{\"path\":\"index.json\"},"
            "\"images\":{\"path\":\"../../images/\"},"
            "\"details\":{\"path\":\"details/\",\"perFile\":1024}}");
        server.routes["/maps/v1/builds/test-1/index.json"] = QByteArrayLiteral(
            "{\"fields\":[\"id\",\"site\",\"name\",\"author\",\"authorId\",\"plays\",\"likes\",\"published\",\"format\",\"size\",\"versions\",\"image\"],"
            "\"rows\":["
            "[\"101\",\"www\",\"War Arena\",\"Alice\",\"1\",5000,100,\"2024-01-01\",\"kgmap\",12345,1,\"img1\"],"
            "[\"202\",\"br\",\"Parkour City\",\"Bob\",\"2\",9000,250,\"2025-05-01\",\"kgmap\",54321,1,\"img2\"]"
            "]}");
        server.routes["/maps/v1/builds/test-1/details/000.json"] = QByteArrayLiteral(
            "["
            "[\"desc1\",\"\",\"\",[[\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"kgmap\",12345,\"\",\"\",[\"https://cdn.openkogama.org/games/aaa.kgmap\"],\"\"]]],"
            "[\"desc2\",\"\",\"\",[[\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"kgmap\",54321,\"\",\"\",[\"https://cdn.openkogama.org/games/bbb.kgmap\"],\"\"]]]"
            "]");
        server.routes["/maps/v1/images/img1.jpg"] = server.image;
        server.routes["/maps/v1/images/img2.jpg"] = server.image;

        ArchiveBrowser browser(ArchiveBrowser::Maps);
        browser.setEndpoints(QUrl(server.url() + "/maps/v1/"));
        browser.ensureLoaded();

        auto *list = browser.findChild<QListWidget *>("archiveMapsList");
        auto *search = browser.findChild<QLineEdit *>("archiveMapSearch");
        auto *region = browser.findChild<QComboBox *>("archiveMapRegionFilter");
        auto *add = browser.findChild<QPushButton *>("archiveAddMapButton");
        QVERIFY(list && search && region && add);

        // Sorted by Most played by default -> Parkour City (9000) first
        QTRY_COMPARE(list->count(), 2);
        QCOMPARE(list->item(0)->text(), QString("Parkour City"));
        QCOMPARE(list->item(1)->text(), QString("War Arena"));

        // Region filter -> www shows only War Arena
        region->setCurrentIndex(region->findData("www"));
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("War Arena"));

        // Reset region and search by author
        region->setCurrentIndex(0);
        search->setText("bob");
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("Parkour City"));

        // Clicking Add fetches detail chunk and emits ImportRequest
        ImportRequest captured;
        QUrl capturedThumb;
        QObject::connect(&browser, &ArchiveBrowser::importRequested, &browser, [&](const ImportRequest &req, const QUrl &thumb) {
            captured = req;
            capturedThumb = thumb;
        });
        add->click();
        QTRY_COMPARE(captured.kind, QString("map"));
        QCOMPARE(captured.name, QString("Parkour City"));
        QCOMPARE(captured.published, QString("2025-05-01"));
        QCOMPARE(captured.sha256, QString(64, 'b'));
        QCOMPARE(captured.urls, QList<QUrl>({QUrl("https://cdn.openkogama.org/games/bbb.kgmap")}));
        QCOMPARE(capturedThumb, QUrl(server.url() + "/maps/v1/images/img2.jpg"));

        // Year filter narrows maps by published year
        search->clear();
        QTRY_COMPARE(list->count(), 2);
        auto *yearFilter = browser.findChild<QComboBox *>("archiveMapYearFilter");
        QVERIFY(yearFilter);
        QVERIFY(yearFilter->findData("2024") > 0);
        yearFilter->setCurrentIndex(yearFilter->findData("2024"));
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("War Arena"));
    }

    void clientVersionMatchingByMapYear()
    {
        const QByteArray versionsJson = QByteArrayLiteral(
            "{\"versions\":["
            "{\"version\":\"3.5.25\",\"timestamp\":1770681600,\"unityVersion\":\"6000.2.7f2\",\"il2cpp\":true,\"zipSize\":40000000,\"unpackedSize\":90000000,\"sha256\":\"aaaa\",\"id\":\"v26\",\"urls\":[\"https://cdn.openkogama.org/v26.zip\"]},"
            "{\"version\":\"2.30.51\",\"timestamp\":1703116800,\"unityVersion\":\"2022.3.13f1\",\"il2cpp\":true,\"zipSize\":30000000,\"unpackedSize\":70000000,\"sha256\":\"bbbb\",\"id\":\"v23b\",\"urls\":[\"https://cdn.openkogama.org/v23b.zip\"]},"
            "{\"version\":\"2.30.63\",\"timestamp\":1697500800,\"unityVersion\":\"2021.3.14f1\",\"il2cpp\":true,\"zipSize\":25000000,\"unpackedSize\":60000000,\"sha256\":\"cccc\",\"id\":\"v23a\",\"urls\":[\"https://cdn.openkogama.org/v23a.zip\"]},"
            "{\"version\":\"2.30.13\",\"timestamp\":1631750400,\"unityVersion\":\"2018.4.32f1\",\"il2cpp\":false,\"zipSize\":20000000,\"unpackedSize\":50000000,\"sha256\":\"dddd\",\"id\":\"v21\",\"urls\":[\"https://cdn.openkogama.org/v21.zip\"]},"
            "{\"version\":\"2.30.3\",\"timestamp\":1608595200,\"unityVersion\":\"2018.4.29f1\",\"il2cpp\":false,\"zipSize\":18000000,\"unpackedSize\":45000000,\"sha256\":\"eeee\",\"id\":\"v20b\",\"urls\":[\"https://cdn.openkogama.org/v20b.zip\"]},"
            "{\"version\":\"2.22.2\",\"timestamp\":1577923200,\"unityVersion\":\"2018.3.14f1\",\"il2cpp\":false,\"zipSize\":18000000,\"unpackedSize\":45000000,\"sha256\":\"ffff\",\"id\":\"v20a\",\"urls\":[\"https://cdn.openkogama.org/v20a.zip\"]},"
            "{\"version\":\"\",\"timestamp\":1327271495,\"unityVersion\":\"3.4.2f2\",\"il2cpp\":false,\"zipSize\":4500000,\"unpackedSize\":14000000,\"sha256\":\"0000\",\"id\":\"v12\",\"urls\":[\"https://cdn.openkogama.org/v12.zip\"]}"
            "]}");
        const QList<Version> versions = InstallDialog::parse(versionsJson);
        QCOMPARE(versions.size(), 7);

        // Exact year matches pick the latest release of that year
        const auto m2020 = InstallDialog::bestForDate(versions, "2020-07-23T14:27:38+00:00");
        QVERIFY(m2020.has_value());
        QCOMPARE(m2020->version, QString("2.30.3"));
        QCOMPARE(InstallDialog::yearOf(*m2020), 2020);

        const auto m2023 = InstallDialog::bestForDate(versions, "2023-04-10");
        QVERIFY(m2023.has_value());
        QCOMPARE(m2023->version, QString("2.30.51"));
        QCOMPARE(InstallDialog::yearOf(*m2023), 2023);

        // Gap year (2022) falls back to the closest timestamp (late 2021)
        const auto m2022 = InstallDialog::bestForDate(versions, "2022-02-15");
        QVERIFY(m2022.has_value());
        QCOMPARE(m2022->version, QString("2.30.13"));

        // Empty-name entry from 2012 is skipped
        const auto m2012 = InstallDialog::bestForDate(versions, "2012-01-22");
        QVERIFY(m2012.has_value());
        QVERIFY(!m2012->version.isEmpty());
    }

    void regamaVersionsStayApart()
    {
        const QByteArray versionsJson = QByteArrayLiteral(
            "{\"regama\":[{\"version\":\"1.25.12.280\",\"regama\":\"0.0.15\",\"timestamp\":1797627646,\"unityVersion\":\"6000.4.10f1\",\"il2cpp\":true,\"sha256\":\"aaaa\",\"urls\":[\"https://cdn.regama.xyz/a.zip\"]}],"
            "\"versions\":[{\"version\":\"3.5.25\",\"timestamp\":1770681600,\"unityVersion\":\"6000.2.7f2\",\"il2cpp\":true,\"sha256\":\"bbbb\",\"urls\":[\"https://cdn.openkogama.org/b.zip\"]}]}");
        const QList<Version> versions = InstallDialog::parse(versionsJson);
        QCOMPARE(versions.size(), 1);
        QCOMPARE(versions.first().title(), QString("3.5.25"));
        const QList<Version> regama = InstallDialog::regama(versionsJson);
        QCOMPARE(regama.size(), 1);
        QCOMPARE(regama.first().title(), QString("Regama 0.0.15"));
        QCOMPARE(regama.first().version, QString("1.25.12.280"));
        QCOMPARE(InstallDialog::regama("{\"versions\":[]}").size(), 8);

        InstallDialog dialog(versionsJson);
        QCOMPARE(dialog.selectedVersion().version, QString("3.5.25"));
        QCOMPARE(dialog.instanceName(), QString("3.5.25"));
        auto *list = dialog.findChild<QTreeView *>("versionsTreeView");
        QCOMPARE(list->model()->rowCount(), 1);
        dialog.findChild<QLineEdit *>("searchLineEdit")->setText("3.5");
        auto *games = dialog.findChild<QTabBar *>("gameTabs");
        games->setCurrentIndex(1);
        QCOMPARE(list->model()->rowCount(), 1);
        QCOMPARE(dialog.selectedVersions().size(), 1);
        QCOMPARE(dialog.instanceName(), QString("Regama 0.0.15"));
        games->setCurrentIndex(0);
        QCOMPARE(dialog.instanceName(), QString("3.5.25"));
    }

    void archiveAvatarsBrowseFilterAndImport()
    {
        MockServer server;
        server.routes["/avatars/v1/latest.json"] = QByteArrayLiteral(
            "{\"format\":1,\"kind\":\"avatars\",\"build\":\"av-1\",\"avatars\":2,"
            "\"cards\":{\"path\":\"cards/\",\"record\":54,\"perFile\":16384},"
            "\"titles\":\"maps.json\"}");

        auto makeCard = [](uchar shaByte, quint32 maps, quint32 cubes, quint8 sources, quint8 image, quint16 pack, quint32 offset, quint32 length, quint16 mapIdx) {
            QByteArray rec(54, '\0');
            for (int i = 0; i < 32; ++i) rec[i] = char(shaByte);
            qToLittleEndian(maps, reinterpret_cast<uchar *>(rec.data() + 32));
            qToLittleEndian(cubes, reinterpret_cast<uchar *>(rec.data() + 36));
            rec[40] = char(sources);
            rec[41] = char(image);
            qToLittleEndian(pack, reinterpret_cast<uchar *>(rec.data() + 42));
            qToLittleEndian(offset, reinterpret_cast<uchar *>(rec.data() + 44));
            qToLittleEndian(length, reinterpret_cast<uchar *>(rec.data() + 48));
            qToLittleEndian(mapIdx, reinterpret_cast<uchar *>(rec.data() + 52));
            return rec;
        };

        QByteArray cards;
        cards.append(makeCard(0x11, 500, 384, 1, 1, 0x01a, 100, 250, 1));
        cards.append(makeCard(0x22, 999, 400, 1, 1, 0x002, 0, 128, 1)); // marked mature in meta.json -> must be excluded
        server.routes["/avatars/v1/builds/av-1/cards/000.bin"] = cards;
        server.routes["/avatars/v1/builds/av-1/maps.json"] = QByteArrayLiteral("[\"\",\"Test Map\"]");
        server.routes["/avatars/meta.json"] = QByteArrayLiteral(
            "{\"build\":\"av-1\",\"fields\":[\"name\",\"type\",\"desc\",\"flags\",\"rating\",\"tags\"],"
            "\"rows\":{"
            "\"1\":[\"Blue Robot\",\"robot\",\"Cool robot\",\"\",\"\",\"scifi\"],"
            "\"2\":[\"Blocked Avatar\",\"human\",\"Should hide\",\"\",\"mature\",\"\"]"
            "}}");
        server.routes["/avatars/v1/builds/av-1/images/" + QString(64, '1') + ".png"] = server.image;

        ArchiveBrowser browser(ArchiveBrowser::Avatars);
        browser.setEndpoints(QUrl(server.url() + "/avatars/v1/"), QUrl(server.url() + "/avatars/meta.json"));
        browser.ensureLoaded();

        auto *list = browser.findChild<QListWidget *>("archiveAvatarsList");
        auto *typeFilter = browser.findChild<QComboBox *>("archiveAvatarTypeFilter");
        auto *add = browser.findChild<QPushButton *>("archiveAddAvatarButton");
        QVERIFY(list && typeFilter && add);

        // Mature avatar #2 is filtered out; only Blue Robot remains
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("Blue Robot"));
        QVERIFY(typeFilter->findData("robot") > 0);

        ImportRequest captured;
        QObject::connect(&browser, &ArchiveBrowser::importRequested, &browser, [&](const ImportRequest &req, const QUrl &) {
            captured = req;
        });
        add->click();
        QCOMPARE(captured.kind, QString("avatar"));
        QCOMPARE(captured.name, QString("Blue Robot"));
        QCOMPARE(captured.sha256, QString(64, '1'));
        QCOMPARE(captured.offset, qint64(100));
        QCOMPARE(captured.length, qint64(250));
        QCOMPARE(captured.urls, QList<QUrl>({QUrl(server.url() + "/avatars/v1/builds/av-1/packs/01a.bin")}));
    }

    void archiveModelsMultiSelectAndImport()
    {
        MockServer server;
        server.routes["/models/v2/latest.json"] = QByteArrayLiteral(
            "{\"format\":3,\"build\":\"mod-1\",\"models\":3,"
            "\"cards\":{\"path\":\"cards/\",\"record\":57,\"perFile\":16384},"
            "\"titles\":\"maps.json\"}");

        auto makeModelCard = [](uchar shaByte, quint32 maps, quint32 cubes, float scale, quint8 image, quint16 pack, quint32 offset, quint32 length, quint16 mapIdx) {
            QByteArray rec(57, '\0');
            for (int i = 0; i < 32; ++i) rec[i] = char(shaByte);
            qToLittleEndian(maps, reinterpret_cast<uchar *>(rec.data() + 32));
            qToLittleEndian(cubes, reinterpret_cast<uchar *>(rec.data() + 36));
            quint32 bits = 0;
            std::memcpy(&bits, &scale, sizeof bits);
            qToLittleEndian(bits, reinterpret_cast<uchar *>(rec.data() + 40));
            rec[44] = char(image);
            qToLittleEndian(pack, reinterpret_cast<uchar *>(rec.data() + 45));
            qToLittleEndian(offset, reinterpret_cast<uchar *>(rec.data() + 47));
            qToLittleEndian(length, reinterpret_cast<uchar *>(rec.data() + 51));
            qToLittleEndian(mapIdx, reinterpret_cast<uchar *>(rec.data() + 55));
            return rec;
        };

        QByteArray cards;
        cards.append(makeModelCard(0xaa, 600, 286, 0.25f, 1, 0x005, 100, 300, 1));
        cards.append(makeModelCard(0xbb, 400, 120, 0.5f, 1, 0x007, 50, 200, 1));
        cards.append(makeModelCard(0xcc, 900, 500, 1.0f, 1, 0x009, 0, 100, 1)); // mature -> excluded
        server.routes["/models/v2/builds/mod-1/cards/000.bin"] = cards;
        server.routes["/models/v2/builds/mod-1/maps.json"] = QByteArrayLiteral("[\"\",\"Space Map\"]");
        server.routes["/models/meta.json"] = QByteArrayLiteral(
            "{\"build\":\"mod-1\",\"fields\":[\"name\",\"type\",\"desc\",\"flags\",\"rating\",\"tags\"],"
            "\"rows\":{"
            "\"1\":[\"White Hovercraft\",\"vehicle\",\"Sci-fi craft\",\"\",\"\",\"scifi\"],"
            "\"2\":[\"Round Tree\",\"plant\",\"Green tree\",\"\",\"\",\"nature\"],"
            "\"3\":[\"Hidden Model\",\"other\",\"Blocked\",\"\",\"mature\",\"\"]"
            "}}");

        ArchiveBrowser browser(ArchiveBrowser::Models);
        browser.setEndpoints(QUrl(server.url() + "/models/v2/"), QUrl(server.url() + "/models/meta.json"));
        browser.ensureLoaded();

        auto *list = browser.findChild<QListWidget *>("archiveModelsList");
        auto *add = browser.findChild<QPushButton *>("archiveAddModelButton");
        QVERIFY(list && add);

        // Mature #3 excluded; #1 and #2 remain
        QTRY_COMPARE(list->count(), 2);
        QCOMPARE(list->item(0)->text(), QString("White Hovercraft"));
        QCOMPARE(list->item(1)->text(), QString("Round Tree"));

        // Multi-select both items
        list->selectAll();
        QCOMPARE(list->selectedItems().size(), 2);
        QVERIFY(add->text().contains("2"));

        QList<ImportRequest> captured;
        QObject::connect(&browser, &ArchiveBrowser::importRequested, &browser, [&](const ImportRequest &req, const QUrl &) {
            captured.append(req);
        });
        add->click();
        QCOMPARE(captured.size(), 2);
        QCOMPARE(captured[0].kind, QString("model"));
        QCOMPARE(captured[0].name, QString("White Hovercraft"));
        QCOMPARE(captured[0].scale, QString("0.25"));
        QCOMPARE(captured[0].offset, qint64(100));
        QCOMPARE(captured[0].length, qint64(300));
        QCOMPARE(captured[1].name, QString("Round Tree"));
        QCOMPARE(captured[1].scale, QString("0.5"));
    }

    void downloadManagerQueueAndPopup()
    {
        DownloadManager manager;
        DownloadsPopup popup(&manager);

        ImportRequest req;
        req.kind = "model";
        req.name = "Test Model";
        req.urls = {QUrl("http://127.0.0.1:9/unreachable")};

        // Enqueue 5 jobs -> max 3 running concurrently, 2 queued
        QVector<int> ids;
        for (int i = 0; i < 5; ++i) {
            req.name = QString("Model %1").arg(i + 1);
            ids.append(manager.enqueue(req, {}, "3.5.25"));
        }
        QCOMPARE(manager.entries().size(), 5);
        QVERIFY(manager.runningCount() <= DownloadManager::MaxConcurrent);
        QCOMPARE(manager.activeCount(), 5);

        // Cancel all and clear finished
        manager.cancelAll();
        QCOMPARE(manager.activeCount(), 0);
        for (int id : ids)
            QCOMPARE(manager.entryById(id)->state, DownloadEntry::Cancelled);

        manager.clearFinished();
        QCOMPARE(manager.entries().size(), 0);
    }

    void resizableWindowPatchRewritesAndRestoresOldUnityPlayerSettings()
    {
        auto buildAssets = [](quint32 format, const QByteArray &unityVersion, const QByteArray &playerSettings) {
            QByteArray meta;
            auto appendLE32 = [&](quint32 v) {
                char buf[4];
                qToLittleEndian(v, buf);
                meta.append(buf, 4);
            };
            auto appendLE16 = [&](quint16 v) {
                char buf[2];
                qToLittleEndian(v, buf);
                meta.append(buf, 2);
            };
            auto appendLE64 = [&](quint64 v) {
                char buf[8];
                qToLittleEndian(v, buf);
                meta.append(buf, 8);
            };
            meta.append(unityVersion);
            meta.append('\0');
            appendLE32(5);
            meta.append('\0');
            appendLE32(1);
            appendLE32(129);
            if (format >= 16) meta.append('\0');
            if (format >= 17) appendLE16(0xFFFF);
            meta.append(QByteArray(16, '\0'));
            appendLE32(1);
            while ((meta.size() % 4) != 0) meta.append('\0');
            appendLE64(1);
            if (format >= 22) appendLE64(0); else appendLE32(0);
            appendLE32(quint32(playerSettings.size()));
            appendLE32(0);
            if (format < 16) {
                appendLE16(129);
                appendLE16(0);
            }
            if (format == 15 || format == 16) meta.append('\0');

            const qint64 headerSize = format >= 22 ? 48 : 20;
            const qint64 dataOffset = ((headerSize + meta.size() + 15) / 16) * 16;
            const qint64 fileSize = dataOffset + playerSettings.size();
            QByteArray out(int(dataOffset), '\0');
            char *h = out.data();
            if (format >= 22) {
                qToBigEndian<quint32>(format, h + 8);
                qToBigEndian<quint32>(quint32(meta.size()), h + 20);
                qToBigEndian<quint64>(quint64(fileSize), h + 24);
                qToBigEndian<quint64>(quint64(dataOffset), h + 32);
            } else {
                qToBigEndian<quint32>(quint32(meta.size()), h);
                qToBigEndian<quint32>(quint32(fileSize), h + 4);
                qToBigEndian<quint32>(format, h + 8);
                qToBigEndian<quint32>(quint32(dataOffset), h + 12);
            }
            memcpy(out.data() + headerSize, meta.constData(), size_t(meta.size()));
            out.append(playerSettings);
            return out;
        };

        {
            QByteArray ps(256, '\0');
            memset(ps.data() + 112, 0xFF, 8);
            ps[112 + 12] = 2;
            ps[112 + 33] = 1;
            ps[112 + 34] = 0;
            const QByteArray raw = buildAssets(15, "5.2.4f1", ps);
            const qint64 rwPos = raw.size() - ps.size() + 112 + 34;

            QTemporaryDir inst;
            QVERIFY(inst.isValid());
            QVERIFY(QDir(inst.path()).mkpath("kogama_Data"));
            const QString file = inst.path() + "/kogama_Data/mainData";
            {
                QFile f(file);
                QVERIFY(f.open(QIODevice::WriteOnly));
                QCOMPARE(f.write(raw), raw.size());
            }

            Settings::setClientPatch("resizable-window", true);
            const QStringList notes = ClientPatches::apply(inst.path(), "http://127.0.0.1:1", "1.31.2.463", std::nullopt);
            QVERIFY(notes.contains("the game window can be resized and maximized"));
            QVERIFY(QFile::exists(file + ".original"));
            {
                QFile f(file);
                QVERIFY(f.open(QIODevice::ReadOnly));
                const QByteArray patched = f.readAll();
                QCOMPARE(patched.size(), raw.size());
                QCOMPARE(quint8(patched[rwPos]), quint8(1));
            }

            Settings::setClientPatch("resizable-window", false);
            const QStringList restoreNotes = ClientPatches::apply(inst.path(), "http://127.0.0.1:1", "1.31.2.463", std::nullopt);
            QVERIFY(!restoreNotes.isEmpty());
            QVERIFY(!QFile::exists(file + ".original"));
            {
                QFile f(file);
                QVERIFY(f.open(QIODevice::ReadOnly));
                QCOMPARE(f.readAll(), raw);
            }
            Settings::setClientPatch("resizable-window", true);
        }

        {
            QByteArray ps(420, '\0');
            memset(ps.data() + 280, 0xFF, 8);
            ps[280 + 8] = 2;
            ps[280 + 44] = 1;
            ps[280 + 45] = 0;
            const QByteArray cat = "public.app-category.games";
            qToLittleEndian<quint32>(quint32(cat.size()), ps.data() + 280 + 48);
            memcpy(ps.data() + 280 + 52, cat.constData(), size_t(cat.size()));
            const QByteArray raw = buildAssets(17, "2018.4.29f1", ps);
            const qint64 rwPos = raw.size() - ps.size() + 280 + 45;

            QTemporaryDir inst;
            QVERIFY(inst.isValid());
            QVERIFY(QDir(inst.path()).mkpath("kogama_Data"));
            const QString file = inst.path() + "/kogama_Data/globalgamemanagers";
            {
                QFile f(file);
                QVERIFY(f.open(QIODevice::WriteOnly));
                QCOMPARE(f.write(raw), raw.size());
            }

            Settings::setClientPatch("resizable-window", true);
            const QStringList notes = ClientPatches::apply(inst.path(), "http://127.0.0.1:1", "2.30.3", std::nullopt);
            QVERIFY(notes.contains("the game window can be resized and maximized"));
            {
                QFile f(file);
                QVERIFY(f.open(QIODevice::ReadOnly));
                QCOMPARE(quint8(f.readAll()[rwPos]), quint8(1));
            }
        }

        {
            QByteArray ps(460, '\0');
            memset(ps.data() + 332, 0xFF, 8);
            ps[332 + 66] = 1;
            ps[332 + 67] = 1;
            const QByteArray cat = "public.app-category.games";
            qToLittleEndian<quint32>(quint32(cat.size()), ps.data() + 332 + 72);
            memcpy(ps.data() + 332 + 76, cat.constData(), size_t(cat.size()));
            const QByteArray raw = buildAssets(22, "2022.3.13f1", ps);

            QTemporaryDir inst;
            QVERIFY(inst.isValid());
            QVERIFY(QDir(inst.path()).mkpath("kogama_Data"));
            const QString file = inst.path() + "/kogama_Data/globalgamemanagers";
            {
                QFile f(file);
                QVERIFY(f.open(QIODevice::WriteOnly));
                QCOMPARE(f.write(raw), raw.size());
            }

            Settings::setClientPatch("resizable-window", true);
            const QStringList notes = ClientPatches::apply(inst.path(), "http://127.0.0.1:1", "3.1.22", std::nullopt);
            QVERIFY(notes.isEmpty());
            QVERIFY(!QFile::exists(file + ".original"));
        }
    }

#ifndef Q_OS_WIN
    void protonRuntimePreparesProcessAndPaths()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        const QString fakeProtonDir = temp.path() + "/GE-Proton11-14-x86_64";
        QVERIFY(QDir().mkpath(fakeProtonDir));
        const QString fakeProton = fakeProtonDir + "/proton";
        {
            QFile f(fakeProton);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("#!/bin/sh\nexit 0\n");
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }

        const QString fakeExe = temp.path() + "/KoGaMa.exe";
        {
            QFile f(fakeExe);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("MZ\x90\x00");
        }

        const QString compat = temp.path() + "/compat";
        qputenv("OPENKOGAMA_PROTON", fakeProton.toUtf8());
        qputenv("STEAM_COMPAT_DATA_PATH", compat.toUtf8());
        auto cleanup = qScopeGuard([]() {
            qunsetenv("OPENKOGAMA_PROTON");
            qunsetenv("STEAM_COMPAT_DATA_PATH");
        });

        QCOMPARE(GameRuntime::activeProton(), QFileInfo(fakeProton).absoluteFilePath());
        QVERIFY(GameRuntime::wineAvailable());
        QCOMPARE(GameRuntime::gameHome(), QDir::cleanPath(compat + "/pfx/drive_c/users/steamuser"));
        QCOMPARE(GameRuntime::windowsPath(compat + "/pfx/drive_c/users/steamuser/test.log"),
                 QString("C:\\users\\steamuser\\test.log"));
        QCOMPARE(GameRuntime::windowsPath("/tmp/game.log"), QString("Z:\\tmp\\game.log"));

        QProcess proc;
        proc.setProgram(fakeExe);
        proc.setArguments({"-logFile", "Z:\\tmp\\game.log"});
        GameRuntime::prepare(&proc);

        QCOMPARE(proc.program(), QFileInfo(fakeProton).absoluteFilePath());
        QCOMPARE(proc.arguments(), QStringList({"run", fakeExe, "-logFile", "Z:\\tmp\\game.log"}));
        QCOMPARE(proc.processEnvironment().value("STEAM_COMPAT_DATA_PATH"), QDir::cleanPath(compat));
        QCOMPARE(proc.processEnvironment().value("STEAM_COMPAT_CLIENT_INSTALL_PATH"), QDir::cleanPath(compat));
        QVERIFY(!proc.processEnvironment().value("WINEDLLOVERRIDES").contains("winhttp"));

        QFile loader(temp.path() + "/winhttp.dll");
        QVERIFY(loader.open(QIODevice::WriteOnly));
        QProcess modded;
        QProcessEnvironment given = QProcessEnvironment::systemEnvironment();
        given.insert("WINEDLLOVERRIDES", "dxgi=n");
        modded.setProcessEnvironment(given);
        modded.setProgram(fakeExe);
        GameRuntime::prepare(&modded);
        QCOMPARE(modded.processEnvironment().value("WINEDLLOVERRIDES"), QString("dxgi=n;winhttp=n,b"));

        // Only builds inside OpenKogama's managed proton/runtimes directory are listed
        const QString managedRoot = QDir::cleanPath(Paths::data() + "/proton/runtimes") + "/";
        for (const GameRuntime::ProtonBuild &b : GameRuntime::installedProtons())
            QVERIFY(QDir::cleanPath(b.path).startsWith(managedRoot));
    }
#endif

    void tunneledJoinNeverAppliesTcpPatch()
    {
        MockServer server;
        server.routes["/api/server"] = QByteArrayLiteral(
            "{\"title\":\"Hosted\",\"udp\":9,\"features\":[\"player\",\"tcp\"]}");
        const auto features = ServerFeatures::fetch(server.url());
        QVERIFY(features.has_value());
        QVERIFY(features->contains("tcp"));
        QCOMPARE(ServerFeatures::udpPort(server.url()), 9);

        QTemporaryDir inst;
        QVERIFY(inst.isValid());
        Settings::setClientPatch("tcp", true);

        QStringList active;
        QElapsedTimer timer;
        timer.start();
        const QStringList notes = ClientPatches::apply(inst.path(), server.url(), "3.5.18", features, &active, nullptr, true);
        QVERIFY(timer.elapsed() < 1500);
        QVERIFY(!active.contains("tcp"));
        for (const QString &note : notes)
            QVERIFY(!note.contains("TCP"));
    }

    void cleanupTestCase()
    {
        QDir(Paths::data() + "/cache").removeRecursively();
        const QString settings = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/settings.ini";
        QFile::remove(settings);
        QDir().rmdir(QFileInfo(settings).absolutePath());
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QString package = app.arguments().value(1);
    if (package == "tunnel") {
        QTextStream out(stdout);
        if (app.arguments().value(2) == "host") {
            out << "code ABCDEF" << Qt::endl << "players 1" << Qt::endl;
            QThread::sleep(5);
            return 0;
        }
        out << "found {\"title\":\"Fake world (Ann)\",\"version\":\"3.5.20\",\"world\":4}" << Qt::endl;
        return 0;
    }
    const bool prefixed = package.startsWith("kogamaPackage:");
    const QByteArray session = QByteArray::fromBase64(package.mid(prefixed ? 14 : 0).toLatin1());
    if (session.startsWith("http")) {
        QFile capture(QDir::current().filePath("launch-capture.json"));
        if (!capture.open(QIODevice::WriteOnly)) return 1;
        capture.write(QJsonDocument(QJsonObject{{"session", QString::fromUtf8(session)}, {"prefixed", prefixed},
            {"cwd", QDir::currentPath()}}).toJson());
        return 0;
    }
    QTranslator english;
    if (english.load("launcher_en", LAUNCHER_TRANSLATIONS)) app.installTranslator(&english);
    ServersPageTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "serverspage_test.moc"
