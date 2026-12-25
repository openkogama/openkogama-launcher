#include "eventgame.h"
#include "gamelauncher.h"
#include "gameruntime.h"
#include "launchdialog.h"
#include "paths.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSaveFile>
#include <QUrlQuery>
#include <QWidget>
#include <QtCore/private/qzipreader_p.h>

namespace {

constexpr int Timeout = 60000;
constexpr int PingTimeout = 1000;
constexpr int PingAttempts = 200;
constexpr int PingPause = 150;
constexpr int LookEvery = 5000;
constexpr int StopTimeout = 5000;
constexpr int ShaShown = 12;
const QStringList CheckedPlugins = {
    "bdb2f461cc843dd6ef670c28a0c27140a028dc7dd1a2108adfec6bbbb111d543",
    "7576f9cf908a89a72d17720c5d36cef38131d838d41b9e2440ba2d310ffb6979",
};
const QUrl CheckedPluginsList("https://raw.githubusercontent.com/openkogama/data/main/checked-plugins.json");

QByteArray contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

bool matches(const QByteArray &data, const QString &sha256)
{
    return !sha256.isEmpty() && QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == sha256.toLatin1();
}

bool unpack(const QString &archive, const QString &folder, const QStringList &checked)
{
    QZipReader zip(archive);
    if (!zip.isReadable()) return false;
    for (const QZipReader::FileInfo &entry : zip.fileInfoList()) {
        if (!entry.isFile) continue;
        const QString name = QDir::cleanPath(entry.filePath);
        if (QDir::isAbsolutePath(name) || name.startsWith("..") || name.contains(':')) return false;
        const QByteArray data = zip.fileData(entry.filePath);
        const bool settings = name.startsWith("data/") && name.endsWith(".json");
        if (!settings && !checked.contains(QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex()))) return false;
        const QString target = QDir(folder).filePath(name);
        if ((!settings || !QFileInfo::exists(target)) && !write(target, data)) return false;
    }
    return true;
}

}

EventGame::EventGame(const EventMap &map, const QString &path, const QString &exe, QWidget *owner)
    : QObject(owner)
    , m_map(map)
    , m_path(path)
    , m_exe(exe)
    , m_folder(QStringLiteral("%1/event/%2/%3-%4").arg(Paths::data(), map.contest, QString::number(map.id), map.sha256.left(ShaShown) + map.pluginSha256.left(ShaShown)))
    , m_url(map.server)
    , m_owner(owner)
    , m_net(new QNetworkAccessManager(this))
{
    m_look.setInterval(LookEvery);
    connect(&m_look, &QTimer::timeout, this, &EventGame::look);
}

EventGame::~EventGame()
{
    if (m_server) m_server->kill();
}

void EventGame::start()
{
    if (!m_map.server.isEmpty()) {
        play(m_map.world);
        return;
    }
    emit stage(tr("Downloading..."));
    download(m_map.file, m_map.sha256, m_folder + "/map", [this]() {
        if (m_map.plugin.isEmpty()) {
            startServer();
            return;
        }
        download(m_map.plugin, m_map.pluginSha256, m_folder + "/plugin.zip", [this]() { addPlugin(); });
    });
}

void EventGame::addPlugin()
{
    const QString archive = m_folder + "/plugin.zip";
    const QString folder = m_folder + "/plugins";
    if (unpack(archive, folder, CheckedPlugins)) {
        startServer();
        return;
    }
    QNetworkRequest request(CheckedPluginsList);
    request.setTransferTimeout(Timeout);
    then(m_net->get(request), [this, archive, folder](QNetworkReply *reply) {
        const QStringList checked = CheckedPlugins + QJsonDocument::fromJson(reply->readAll()).object().keys();
        if (reply->error() != QNetworkReply::NoError) finish(tr("Could not download this map. Check your internet connection and try again."));
        else if (unpack(archive, folder, checked)) startServer();
        else finish(tr("The plugin of this map is not on the list of checked plugins. Update the launcher and try again."));
    });
}

void EventGame::then(QNetworkReply *reply, const std::function<void(QNetworkReply *)> &done)
{
    connect(reply, &QNetworkReply::finished, this, [this, reply, done]() {
        reply->deleteLater();
        if (!m_finished) done(reply);
    });
}

void EventGame::download(const QUrl &url, const QString &sha256, const QString &file, const std::function<void()> &next)
{
    if (matches(contents(file), sha256)) {
        next();
        return;
    }
    QNetworkRequest request(url);
    request.setTransferTimeout(Timeout);
    then(m_net->get(request), [this, sha256, file, next](QNetworkReply *reply) {
        const QByteArray data = reply->readAll();
        if (reply->error() != QNetworkReply::NoError || !matches(data, sha256)) {
            finish(tr("Could not download this map. Check your internet connection and try again."));
            return;
        }
        if (write(file, data)) next();
        else finish(tr("Could not save this map. Check if there is free space on the disk."));
    });
}

void EventGame::startServer()
{
    emit stage(tr("Starting..."));
    const int http = LaunchDialog::freePort(false);
    int photon = LaunchDialog::freePort(true);
    while (photon != 0 && photon == http) photon = LaunchDialog::freePort(true);
    if (http == 0 || photon == 0) {
        finish(tr("Could not start the server of this map."));
        return;
    }
    m_url = "http://127.0.0.1:" + QString::number(http);
    m_server = new QProcess(m_owner);
    m_server->setProgram(GameRuntime::serverProgram());
    m_server->setWorkingDirectory(m_folder);
    m_server->setArguments({"--http", QString::number(http), "--photon", QString::number(photon), "--bundles", Paths::serverData() + "/bundles"});
    m_server->setStandardOutputFile(QProcess::nullDevice());
    m_server->setStandardErrorFile(QProcess::nullDevice());
    GameRuntime::prepare(m_server);
    connect(m_server, &QProcess::finished, m_server, &QObject::deleteLater);
    m_server->start();
    waitForServer(PingAttempts);
}

void EventGame::waitForServer(int attempts)
{
    if (attempts == 0 || !m_server || m_server->state() == QProcess::NotRunning) {
        finish(tr("Could not start the server of this map."));
        return;
    }
    QNetworkRequest request(QUrl(m_url + "/api/server"));
    request.setTransferTimeout(PingTimeout);
    then(m_net->get(request), [this, attempts](QNetworkReply *reply) {
        const QJsonObject server = QJsonDocument::fromJson(reply->readAll()).object();
        if (server.contains("title") && !server.value("starting").toBool()) addMap();
        else QTimer::singleShot(PingPause, this, [this, attempts]() { waitForServer(attempts - 1); });
    });
}

void EventGame::addMap()
{
    const QString marker = m_folder + "/world";
    if (const int world = contents(marker).toInt(); world > 0) {
        play(world);
        return;
    }
    QUrl url(m_url + "/api/worlds/import");
    QUrlQuery query;
    query.addQueryItem("name", QString::fromLatin1(QUrl::toPercentEncoding(m_map.name)));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setTransferTimeout(Timeout);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
    then(m_net->post(request, contents(m_folder + "/map")), [this, marker](QNetworkReply *reply) {
        const int world = QJsonDocument::fromJson(reply->readAll()).object().value("id").toInt();
        if (world <= 0) {
            finish(tr("Could not open this map."));
            return;
        }
        write(marker, QByteArray::number(world));
        play(world);
    });
}

void EventGame::play(int world)
{
    emit stage(tr("Starting..."));
    m_client = GameLauncher::start(m_path, m_exe, m_url, "play", world, m_owner, m_owner);
    if (!m_client) {
        finish();
        return;
    }
    connect(m_client, &QProcess::finished, this, [this]() { finish(); });
    emit stage(tr("Game is running"));
    emit launched(m_client);
    m_look.start();
}

void EventGame::look()
{
    if (!m_map.server.isEmpty()) {
        emit playing();
        return;
    }
    QNetworkRequest request(QUrl(m_url + "/api/admin/players"));
    request.setTransferTimeout(PingTimeout);
    then(m_net->get(request), [this](QNetworkReply *reply) {
        for (const QJsonValue &player : QJsonDocument::fromJson(reply->readAll()).array()) {
            if (player.toObject().value("mode").toString() != "play") continue;
            emit playing();
            return;
        }
    });
}

void EventGame::stopServer()
{
    if (!m_server) return;
    QProcess *server = m_server;
    m_server = nullptr;
    auto *net = new QNetworkAccessManager(server);
    QNetworkRequest request(QUrl(m_url + "/shutdown"));
    request.setTransferTimeout(StopTimeout);
    net->get(request);
    QTimer::singleShot(StopTimeout, server, [server]() { server->kill(); });
}

void EventGame::finish(const QString &error)
{
    if (m_finished) return;
    m_finished = true;
    m_look.stop();
    stopServer();
    emit finished(error);
    deleteLater();
}
