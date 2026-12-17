#include "webplayerruntime.h"
#include "dialogs.h"
#include "gameruntime.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtCore/private/qzipreader_p.h>
#include <memory>

namespace {

struct Piece {
    QString url;
    QByteArray sha256;
    QStringList files;
};

const Piece Runtime = {"https://cdn.openkogama.org/webplayer/unity-webplayer-4.6.6f2-win.zip",
    "ae15b89a3cb3bd37401bcba04a94daf6617414ae547e9c1e78d89f2ec7f1a056",
    {"loader/npUnity3D32.dll", "player/Stable3.x.x/webplayer_win.dll", "mono/Stable3.x.x/mono-1-vc.dll"}};
const Piece Unity5 = {"https://cdn.openkogama.org/webplayer/unity-webplayer-stable5-5.3.8f1-win.zip",
    "26128d29a20980e2fef2e2ca253796b456e231c20bc351cc6702d838214d5399",
    {"player/Stable5.x.x/webplayer_win.dll", "mono/Stable5.x.x/mono-1-vc.dll"}};

QString runtimeRoot() {
    return GameRuntime::gameHome() + "/AppData/LocalLow/Unity/WebPlayer";
}

bool installed(const Piece &piece) {
    QDir root(runtimeRoot());
    for (const QString &file : piece.files)
        if (!root.exists(file)) return false;
    return true;
}

QString engineFamily(const QString &file) {
    QFile game(file);
    if (!game.open(QIODevice::ReadOnly)) return {};
    const QByteArray head = game.read(64);
    const qsizetype start = head.indexOf('\0') + 5;
    const qsizetype end = start > 4 ? head.indexOf('\0', start) : -1;
    return end > start ? QString::fromLatin1(head.mid(start, end - start)) : QString();
}

void registerRuntime() {
    static bool done = false;
    if (done) return;
    const QString key = QStringLiteral("HKEY_CURRENT_USER\\Software\\Unity\\WebPlayer");
    const QString directory = GameRuntime::windowsPath(runtimeRoot());
    if (GameRuntime::registryValue(key, "Directory") == directory) {
        done = true;
        return;
    }
    if (!GameRuntime::setRegistryValue(key, "Directory", directory)) return;
    GameRuntime::setRegistryValue(key, "UnityWebPlayerReleaseChannel", "Stable");
    GameRuntime::setRegistryValue(key, "UnityWebPlayerDevelopment", "no");
    done = true;
}

bool install(const Piece &piece, QWidget *parent) {
    QProgressDialog progress(QCoreApplication::translate("WebPlayerRuntime", "Downloading Unity Web Player..."), QCoreApplication::translate("WebPlayerRuntime", "Cancel"), 0, 100, parent);
    progress.setWindowTitle("Unity Web Player");
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);

    QNetworkAccessManager net;
    QNetworkReply *reply = net.get(QNetworkRequest(QUrl(piece.url)));
    QObject::connect(reply, &QNetworkReply::downloadProgress, &progress, [&progress](qint64 received, qint64 total) {
        if (total > 0)
            progress.setValue(int(received * 100 / total));
    });
    QObject::connect(&progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);

    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        if (reply->error() != QNetworkReply::OperationCanceledError)
            Dialogs::warning(parent, "Unity Web Player", QCoreApplication::translate("WebPlayerRuntime", "Download failed: %1").arg(reply->errorString()));
        return false;
    }

    QByteArray data = reply->readAll();
    if (QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() != piece.sha256) {
        Dialogs::warning(parent, "Unity Web Player", QCoreApplication::translate("WebPlayerRuntime", "The downloaded file is damaged, try again."));
        return false;
    }

    progress.setLabelText(QCoreApplication::translate("WebPlayerRuntime", "Installing Unity Web Player..."));
    progress.setCancelButton(nullptr);

    QBuffer archive(&data);
    archive.open(QIODevice::ReadOnly);
    QDir root(runtimeRoot());
    QZipReader zip(&archive);
    const QList<QZipReader::FileInfo> entries = zip.fileInfoList();
    QSet<QString> folders;
    for (const QZipReader::FileInfo &entry : entries)
        for (qsizetype slash = entry.filePath.indexOf(u'/'); slash > 0; slash = entry.filePath.indexOf(u'/', slash + 1))
            folders.insert(entry.filePath.left(slash));

    QString failed;
    for (const QZipReader::FileInfo &entry : entries) {
        QString path = root.filePath(entry.filePath);
        bool isDir = entry.isDir || folders.contains(entry.filePath);
        QString folder = isDir ? path : QFileInfo(path).absolutePath();
        if (!QDir().mkpath(folder)) {
#ifdef Q_OS_WIN
            failed = QCoreApplication::translate("WebPlayerRuntime", "Could not create the folder %1, check the folder permissions or run the launcher as administrator.").arg(folder);
#else
            failed = QCoreApplication::translate("WebPlayerRuntime", "Could not create the folder %1, check the folder permissions.").arg(folder);
#endif
        } else if (!isDir && entry.isFile) {
            QByteArray content = zip.fileData(entry.filePath);
            if (content.size() != entry.size)
                content = zip.fileData(QString(entry.filePath).replace(u'/', u'\\'));
            QFile file(path);
            if (content.size() != entry.size)
                failed = QCoreApplication::translate("WebPlayerRuntime", "Could not unpack %1 from the download.").arg(entry.filePath);
            else if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size())
#ifdef Q_OS_WIN
                failed = QCoreApplication::translate("WebPlayerRuntime", "Could not write %1 (%2), check your antivirus.").arg(path, file.errorString());
#else
                failed = QCoreApplication::translate("WebPlayerRuntime", "Could not write %1 (%2).").arg(path, file.errorString());
#endif
        }
        if (!failed.isEmpty()) break;
    }
    zip.close();

    if (!failed.isEmpty() || !installed(piece)) {
#ifdef Q_OS_WIN
        const QString removed = QCoreApplication::translate("WebPlayerRuntime", "Files were removed after installing, check your antivirus.");
#else
        const QString removed = QCoreApplication::translate("WebPlayerRuntime", "Files were removed after installing.");
#endif
        Dialogs::warning(parent, "Unity Web Player", QCoreApplication::translate("WebPlayerRuntime", "Could not install to %1\n%2").arg(runtimeRoot(), failed.isEmpty() ? removed : failed));
        return false;
    }
    return true;
}

#ifndef Q_OS_WIN
constexpr quint16 PolicyPort = 843;
const QByteArray PolicyXml =
    QByteArrayLiteral("<?xml version=\"1.0\"?><cross-domain-policy><allow-access-from domain=\"*\" to-ports=\"*\"/></cross-domain-policy>") + '\0';

int unprivilegedPortStart() {
    QFile f("/proc/sys/net/ipv4/ip_unprivileged_port_start");
    if (!f.open(QIODevice::ReadOnly)) return 1024;
    bool ok = false;
    int v = QString::fromLatin1(f.readAll()).trimmed().toInt(&ok);
    return ok ? v : 1024;
}

bool isPolicyPortListening() {
    QTcpSocket probe;
    probe.connectToHost(QHostAddress::LocalHost, PolicyPort);
    const bool open = probe.waitForConnected(150);
    probe.abort();
    return open;
}

bool startFallbackPolicyServer() {
    if (isPolicyPortListening()) return true;
    static QList<QTcpServer *> servers;
    auto bindOne = [](quint16 port) -> bool {
        auto *srv = new QTcpServer(QCoreApplication::instance());
        if (!srv->listen(QHostAddress::LocalHost, port)) {
            srv->deleteLater();
            return false;
        }
        QObject::connect(srv, &QTcpServer::newConnection, srv, [srv]() {
            while (QTcpSocket *client = srv->nextPendingConnection()) {
                QObject::connect(client, &QTcpSocket::disconnected, client, &QObject::deleteLater);
                auto buf = std::make_shared<QByteArray>();
                QObject::connect(client, &QTcpSocket::readyRead, client, [client, buf]() {
                    buf->append(client->read(1024 - buf->size()));
                    if (buf->contains('\0') || buf->size() >= 1024) {
                        if (buf->startsWith("<policy-file-request/>"))
                            client->write(PolicyXml);
                        client->disconnectFromHost();
                    }
                });
            }
        });
        servers.append(srv);
        return true;
    };
    const bool ok = bindOne(PolicyPort);
    if (ok) {
        bindOne(844);
        bindOne(845);
    }
    return ok;
}

bool enablePort843WithPkexec() {
    QProcess proc;
    proc.start("pkexec", {
        "sh", "-c",
        "printf 'net.ipv4.ip_unprivileged_port_start=843\\n' > /etc/sysctl.d/99-openkogama-webplayer.conf "
        "&& sysctl -w net.ipv4.ip_unprivileged_port_start=843"
    });
    if (!proc.waitForStarted(3000)) return false;
    QEventLoop loop;
    QObject::connect(&proc, &QProcess::finished, &loop, &QEventLoop::quit);
    if (proc.state() != QProcess::NotRunning) loop.exec();
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0 && unprivilegedPortStart() <= int(PolicyPort);
}
#endif

}

bool WebPlayerRuntime::isWebPlayerFile(const QString &name) {
    return name.endsWith(".unityweb", Qt::CaseInsensitive) || name.endsWith(".unity3d", Qt::CaseInsensitive);
}

bool WebPlayerRuntime::ensureInstalled(QWidget *parent, const QString &file) {
    if (!GameRuntime::ensureAvailable(parent)) return false;
    if (!installed(Runtime) && !install(Runtime, parent)) return false;
    if (engineFamily(file) == "5.x.x" && !installed(Unity5) && !install(Unity5, parent)) return false;
    registerRuntime();
    return true;
}

bool WebPlayerRuntime::ensurePolicyPort(QWidget *parent) {
#ifdef Q_OS_WIN
    Q_UNUSED(parent);
    return true;
#else
    if (isPolicyPortListening()) return true;
    if (unprivilegedPortStart() <= int(PolicyPort)) {
        startFallbackPolicyServer();
        return true;
    }
    QMessageBox box(parent);
    box.setWindowTitle("Unity Web Player");
    box.setIcon(QMessageBox::Question);
    box.setText(QCoreApplication::translate("WebPlayerRuntime",
        "Older Unity Web Player versions (such as 1.9.0.1) need TCP port 843 for their socket policy, "
        "otherwise the game shows \"Connection Lost\".\n\n"
        "Linux restricts ports below 1024 by default. Enable port 843 now? "
        "(Standard system ports like 22, 80, and 443 stay protected.)"));
    QPushButton *enableBtn = box.addButton(QCoreApplication::translate("WebPlayerRuntime", "Enable port 843"), QMessageBox::AcceptRole);
    QPushButton *anywayBtn = box.addButton(QCoreApplication::translate("WebPlayerRuntime", "Launch anyway"), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(enableBtn);
    box.exec();

    if (box.clickedButton() == anywayBtn) return true;
    if (box.clickedButton() != enableBtn) return false;

    if (!enablePort843WithPkexec()) {
        Dialogs::warning(parent, "Unity Web Player", QCoreApplication::translate("WebPlayerRuntime",
            "Could not enable port 843 automatically.\n\n"
            "You can enable it manually in a terminal:\n"
            "echo 'net.ipv4.ip_unprivileged_port_start=843' | sudo tee /etc/sysctl.d/99-openkogama-webplayer.conf\n"
            "sudo sysctl --system"));
        return false;
    }
    startFallbackPolicyServer();
    return true;
#endif
}
