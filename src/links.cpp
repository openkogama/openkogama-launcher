#include "links.h"
#include "settings.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#ifndef Q_OS_WIN
#include <unistd.h>
#endif

namespace {
const QString Scheme = "openkogama";
constexpr int LinkLimit = 16384;
constexpr int ConnectTimeoutMs = 500;
constexpr int WriteTimeoutMs = 1000;
const QStringList ArchiveHosts = {"openkogama.org", "archive.org"};

QString pipeName()
{
#ifdef Q_OS_WIN
    return "openkogama-launcher-" + qEnvironmentVariable("USERNAME", "user");
#else
    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const QFileInfo runtimeInfo(runtimeDir);
    if (!runtimeDir.isEmpty() && runtimeInfo.isDir() && runtimeInfo.isWritable())
        return runtimeDir + "/openkogama-launcher.sock";
    return "/tmp/openkogama-launcher-" + QString::number(static_cast<qulonglong>(getuid()));
#endif
}

QStringList forwardCandidates()
{
    QStringList names{pipeName()};
#ifndef Q_OS_WIN
    const QString uidPath = "/tmp/openkogama-launcher-" + QString::number(static_cast<qulonglong>(getuid()));
    if (!names.contains(uidPath)) names.append(uidPath);
    const QString legacy = "openkogama-launcher-" + qEnvironmentVariable("USER", "user");
    if (!names.contains(legacy)) names.append(legacy);
#endif
    return names;
}

#ifndef Q_OS_WIN
QString desktopQuoted(const QString &path)
{
    QString quoted = path;
    quoted.replace('\\', "\\\\\\\\").replace('"', "\\\\\"").replace('`', "\\\\`").replace('$', "\\\\$").replace('%', "%%");
    return "\"" + quoted + "\"";
}

bool isSchemeDefaultRegistered()
{
    QProcess check;
    check.start("xdg-mime", {"query", "default", "x-scheme-handler/" + Scheme});
    if (!check.waitForFinished(2000)) return false;
    return QString::fromUtf8(check.readAllStandardOutput()).trimmed() == "openkogama-launcher.desktop";
}

void ensureMimeappsDefault(const QString &path)
{
    const QString key = "x-scheme-handler/" + Scheme;
    QStringList lines;
    QFile in(path);
    if (in.open(QIODevice::ReadOnly))
        lines = QString::fromUtf8(in.readAll()).split('\n');
    in.close();

    auto upsert = [&](const QString &section, const QString &value) {
        const QString header = "[" + section + "]";
        int secIdx = -1;
        for (int i = 0; i < lines.size(); ++i) {
            if (lines[i].trimmed() == header) { secIdx = i; break; }
        }
        if (secIdx < 0) {
            if (!lines.isEmpty() && !lines.last().isEmpty()) lines.append("");
            lines.append(header);
            lines.append(key + "=" + value);
            return;
        }
        int insertAt = secIdx + 1;
        for (int i = secIdx + 1; i < lines.size(); ++i) {
            const QString t = lines[i].trimmed();
            if (t.startsWith('[') && t.endsWith(']')) break;
            if (t.startsWith(key + "=")) {
                lines[i] = key + "=" + value;
                return;
            }
            if (!t.isEmpty()) insertAt = i + 1;
        }
        lines.insert(insertAt, key + "=" + value);
    };

    upsert("Default Applications", "openkogama-launcher.desktop");
    upsert("Added Associations", "openkogama-launcher.desktop;");

    const QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile out(path);
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        out.write(lines.join('\n').toUtf8());
        if (!lines.isEmpty() && !lines.last().isEmpty()) out.write("\n");
    }
}
#endif
}

namespace Links {

QString find(const QStringList &arguments)
{
    for (const QString &argument : arguments.mid(1))
        if (argument.startsWith(Scheme + ":", Qt::CaseInsensitive) && argument.size() <= LinkLimit) return argument;
    return {};
}

QString serverOf(const QString &link)
{
    const QUrl url(link);
    if (url.scheme().compare(Scheme, Qt::CaseInsensitive) != 0 || url.host().compare("join", Qt::CaseInsensitive) != 0) return {};
    return GameServer::addressOf(QUrlQuery(url).queryItemValue("server", QUrl::FullyDecoded));
}

QString signInCodeOf(const QString &link)
{
    const QUrl url(link);
    if (url.scheme().compare(Scheme, Qt::CaseInsensitive) != 0 || url.host().compare("signed-in", Qt::CaseInsensitive) != 0) return {};
    return QUrlQuery(url).queryItemValue("code", QUrl::FullyDecoded).trimmed();
}

bool fromArchive(const QUrl &url)
{
    if (url.scheme() != "https") return false;
    const QString host = url.host();
    for (const QString &allowed : ArchiveHosts)
        if (host == allowed || host.endsWith("." + allowed)) return true;
    return false;
}

std::optional<ImportRequest> importOf(const QString &link)
{
    const QUrl url(link);
    if (url.scheme().compare(Scheme, Qt::CaseInsensitive) != 0 || url.host().compare("import", Qt::CaseInsensitive) != 0) return std::nullopt;

    const QUrlQuery query(url);
    ImportRequest request;
    request.kind = query.queryItemValue("kind", QUrl::FullyDecoded).trimmed().toLower();
    if (request.kind != "map" && request.kind != "model" && request.kind != "avatar" && request.kind != "item") return std::nullopt;
    request.name = query.queryItemValue("name", QUrl::FullyDecoded).trimmed();
    request.sha256 = query.queryItemValue("sha256", QUrl::FullyDecoded).trimmed().toLower();
    request.scale = query.queryItemValue("scale", QUrl::FullyDecoded).trimmed();

    for (const auto &[key, value] : query.queryItems(QUrl::FullyDecoded)) {
        if (key != "url") continue;
        const QUrl source(value);
        if (source.isValid() && fromArchive(source)) request.urls.append(source);
    }
    if (request.urls.isEmpty()) return std::nullopt;

    bool ok = false;
    const qint64 offset = query.queryItemValue("offset", QUrl::FullyDecoded).toLongLong(&ok);
    if (ok && offset >= 0) request.offset = offset;
    const qint64 length = query.queryItemValue("length", QUrl::FullyDecoded).toLongLong(&ok);
    if (ok && length > 0) request.length = length;
    return request;
}

bool forward(const QString &link)
{
    for (const QString &name : forwardCandidates()) {
        QLocalSocket socket;
        socket.connectToServer(name);
        if (!socket.waitForConnected(ConnectTimeoutMs)) continue;
        socket.write(link.toUtf8() + '\n');
        const bool sent = socket.waitForBytesWritten(WriteTimeoutMs);
        socket.disconnectFromServer();
        if (sent) return true;
    }
    return false;
}

void listen(QObject *owner, std::function<void(const QString &)> open)
{
    const QString name = pipeName();
#ifndef Q_OS_WIN
    if (QFileInfo::exists(name)) {
        QLocalSocket probe;
        probe.connectToServer(name);
        if (!probe.waitForConnected(150)) {
            QLocalServer::removeServer(name);
        } else {
            probe.disconnectFromServer();
        }
    }
#endif
    auto *server = new QLocalServer(owner);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(name)) {
        server->deleteLater();
        return;
    }
    QObject::connect(server, &QLocalServer::newConnection, server, [server, open]() {
        while (QLocalSocket *socket = server->nextPendingConnection()) {
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, open]() {
                if (!socket->canReadLine()) {
                    if (socket->bytesAvailable() > LinkLimit) socket->abort();
                    return;
                }
                const QString link = QString::fromUtf8(socket->readLine(LinkLimit + 1)).trimmed();
                socket->disconnectFromServer();
                if (!link.isEmpty()) open(link);
            });
        }
    });
}

void registerScheme()
{
#ifdef Q_OS_WIN
    if (QDir(QCoreApplication::applicationDirPath()).dirName() != "current") return;
    QSettings classes("HKEY_CURRENT_USER\\Software\\Classes\\" + Scheme, QSettings::NativeFormat);
    const QString command = "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" \"%1\"";
    if (classes.value("shell/open/command/Default").toString() == command) return;
    classes.setValue("Default", "URL:OpenKogama");
    classes.setValue("URL Protocol", "");
    classes.setValue("shell/open/command/Default", command);
#else
    QString target = qEnvironmentVariable("APPIMAGE");
    if (target.isEmpty() || !QFileInfo::exists(target))
        target = qEnvironmentVariable("OPENKOGAMA_LAUNCHER_EXE");
    if (target.isEmpty() || !QFileInfo::exists(target))
        target = QCoreApplication::applicationFilePath();
    const QString applications = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    if (target.isEmpty() || applications.isEmpty() || !QDir().mkpath(applications)) return;
    const QString icons = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/icons/hicolor/192x192/apps";
    if (!QFile::exists(icons + "/openkogama-launcher.png") && QDir().mkpath(icons))
        QFile::copy(":/logo.png", icons + "/openkogama-launcher.png");
    const QString entry = QStringLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=OpenKogama\n"
        "Comment=Play classic KoGaMa versions, join servers and manage your worlds\n"
        "Exec=%1 %u\n"
        "Icon=openkogama-launcher\n"
        "Terminal=false\n"
        "Categories=Game;\n"
        "MimeType=x-scheme-handler/%2;\n"
        "StartupWMClass=openkogama-launcher\n"
        "StartupNotify=false\n").arg(desktopQuoted(target), Scheme);
    QFile desktop(applications + "/openkogama-launcher.desktop");
    const bool desktopCurrent = desktop.open(QIODevice::ReadOnly) && QString::fromUtf8(desktop.readAll()) == entry;
    desktop.close();
    if (desktopCurrent && isSchemeDefaultRegistered()) return;
    if (!desktopCurrent) {
        if (!desktop.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
        desktop.write(entry.toUtf8());
        desktop.close();
    }
    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (!configDir.isEmpty()) ensureMimeappsDefault(configDir + "/mimeapps.list");
    if (QFile::exists(applications + "/mimeapps.list")) ensureMimeappsDefault(applications + "/mimeapps.list");
    QProcess::execute("gio", {"mime", "x-scheme-handler/" + Scheme, "openkogama-launcher.desktop"});
    QProcess::execute("xdg-mime", {"default", "openkogama-launcher.desktop", "x-scheme-handler/" + Scheme});
    QProcess::execute("update-desktop-database", {applications});
#endif
}

}
