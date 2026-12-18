#include "settings.h"
#include "paths.h"
#include "tunnel.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QVersionNumber>
#include <algorithm>

namespace {

QSettings store()
{
    return QSettings(Paths::data() + "/settings.ini", QSettings::IniFormat);
}

QString digest(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QHash<QString, QByteArray> &pictures()
{
    static QHash<QString, QByteArray> read;
    return read;
}

QString picturePath(const QString &address)
{
    return Paths::data() + "/cache/servers/" + digest(address) + ".png";
}

QByteArray picture(const QString &address)
{
    const auto known = pictures().constFind(address);
    if (known != pictures().constEnd()) return *known;
    QFile file(picturePath(address));
    const QByteArray bytes = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    pictures().insert(address, bytes);
    return bytes;
}

void keepPicture(const QString &address, const QByteArray &bytes)
{
    if (picture(address) == bytes) return;
    pictures().insert(address, bytes);
    if (bytes.isEmpty()) {
        QFile::remove(picturePath(address));
        return;
    }
    QDir().mkpath(Paths::data() + "/cache/servers");
    QSaveFile file(picturePath(address));
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(bytes);
    file.commit();
}

}

namespace Settings {

QList<GameServer> servers()
{
    QSettings settings = store();
    QList<GameServer> list;
    bool stored = false;
    const auto thumbnail = [&settings, &stored](const QString &address) {
        const QByteArray bytes = settings.value("thumbnail").toByteArray();
        if (bytes.isEmpty()) return picture(address);
        stored = true;
        return bytes;
    };
    int count = settings.beginReadArray("servers");
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        const QString address = settings.value("address").toString().trimmed();
        if (Tunnel::isAddress(address)) {
            const QString code = Tunnel::address(Tunnel::code(address));
            list.append({settings.value("name").toString(), code, settings.value("title").toString(), thumbnail(code), settings.value("clients").toStringList()});
            continue;
        }
        QUrl url(address.contains("://") ? address : "http://" + address);
        if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https")
            || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() || url.port() == 0
            || (!url.path().isEmpty() && url.path() != "/")) continue;
        if (!address.contains("://") && url.port() == -1) url.setPort(8080);
        if (url.path() == "/") url.setPath(QString());
        const QString clean = url.toString(QUrl::StripTrailingSlash);
        list.append({settings.value("name").toString(), clean, settings.value("title").toString(), thumbnail(clean), settings.value("clients").toStringList()});
    }
    settings.endArray();
    if (stored) setServers(list);
    return list;
}

void setServers(const QList<GameServer> &servers)
{
    QSettings settings = store();
    settings.remove("servers");
    settings.beginWriteArray("servers", servers.size());
    for (int i = 0; i < servers.size(); ++i) {
        settings.setArrayIndex(i);
        settings.setValue("name", servers[i].name);
        settings.setValue("address", servers[i].address);
        settings.setValue("title", servers[i].title);
        keepPicture(servers[i].address, servers[i].thumbnail);
        settings.setValue("clients", servers[i].clients);
    }
    settings.endArray();
}

QString publicList()
{
    return store().value("launcher/serverList", "https://list.openkogama.org").toString().trimmed();
}

bool publicView()
{
    return store().value("launcher/publicServers", true).toBool();
}

void setPublicView(bool shown)
{
    store().setValue("launcher/publicServers", shown);
}

QString currentServer()
{
    return store().value("launcher/server").toString();
}

void setCurrentServer(const QString &address)
{
    store().setValue("launcher/server", address);
}

bool rulesSeen(const QString &address, const QStringList &rules)
{
    return store().value("seenRules/" + digest(address)).toString() == digest(rules.join('\n'));
}

void setRulesSeen(const QString &address, const QStringList &rules)
{
    store().setValue("seenRules/" + digest(address), digest(rules.join('\n')));
}

QString lastInstance()
{
    return store().value("launcher/lastInstance").toString();
}

void setLastInstance(const QString &path)
{
    store().setValue("launcher/lastInstance", path);
}

QString nickname()
{
    return store().value("player/nickname").toString();
}

void setNickname(const QString &name)
{
    store().setValue("player/nickname", name);
}

QString accountsUrl()
{
    QString url = store().value("account/url", "https://accounts.openkogama.org").toString().trimmed();
    while (url.endsWith('/')) url.chop(1);
    return url;
}

QString accountsSite()
{
    return store().value("account/site", "https://openkogama.org/account/").toString().trimmed();
}

QString eventUrl()
{
    return store().value("event/url", accountsUrl() + "/event").toString().trimmed();
}

QString accountVerifier()
{
    return store().value("account/verifier").toString();
}

void setAccountVerifier(const QString &verifier)
{
    if (verifier.isEmpty()) store().remove("account/verifier");
    else store().setValue("account/verifier", verifier);
}

QString accountName()
{
    return store().value("account/name").toString();
}

QByteArray accountToken()
{
    return store().value("account/token").toByteArray();
}

void setAccount(const QString &name, const QByteArray &token)
{
    QSettings settings = store();
    settings.setValue("account/name", name);
    settings.setValue("account/token", token);
}

void forgetAccount()
{
    QSettings settings = store();
    settings.remove("account/name");
    settings.remove("account/token");
}

QString rendezvous()
{
    return store().value("p2p/rendezvous").toString();
}

QString publicSecret()
{
    const QString secret = store().value("p2p/secret").toString();
    return secret.size() >= Tunnel::SecretLength ? secret : newPublicSecret();
}

QString newPublicSecret()
{
    const QString secret = Tunnel::newSecret();
    store().setValue("p2p/secret", secret);
    return secret;
}

int hostWorld()
{
    return store().value("p2p/world").toInt();
}

void setHostWorld(int world)
{
    store().setValue("p2p/world", world);
}

bool consoleOnLaunch()
{
    return store().value("console/showOnLaunch", false).toBool();
}

bool consoleOnCrash()
{
    return store().value("console/showOnCrash", true).toBool();
}

void setConsoleOnLaunch(bool enabled)
{
    store().setValue("console/showOnLaunch", enabled);
}

void setConsoleOnCrash(bool enabled)
{
    store().setValue("console/showOnCrash", enabled);
}

bool discordPresence()
{
    return store().value("discord/presence", true).toBool();
}

void setDiscordPresence(bool enabled)
{
    store().setValue("discord/presence", enabled);
}

QString socialStatus()
{
    const QString status = store().value("social/status").toString();
    return status == "away" || status == "invisible" ? status : QStringLiteral("online");
}

void setSocialStatus(const QString &status)
{
    store().setValue("social/status", status);
}

bool socialNotifications()
{
    return store().value("social/notifications", true).toBool();
}

void setSocialNotifications(bool enabled)
{
    store().setValue("social/notifications", enabled);
}

bool socialMuted(const QString &who)
{
    return store().value("social/muted").toStringList().contains(who);
}

void setSocialMuted(const QString &who, bool muted)
{
    QSettings settings = store();
    QStringList list = settings.value("social/muted").toStringList();
    list.removeAll(who);
    if (muted) list.append(who);
    settings.setValue("social/muted", list);
}

bool friendsShown()
{
    return store().value("social/shown", true).toBool();
}

void setFriendsShown(bool shown)
{
    store().setValue("social/shown", shown);
}

bool friendsCollapsed()
{
    return store().value("social/collapsed", false).toBool();
}

void setFriendsCollapsed(bool collapsed)
{
    store().setValue("social/collapsed", collapsed);
}

bool clientPatch(const QString &id)
{
    return store().value("clientPatches/" + id, true).toBool();
}

void setClientPatch(const QString &id, bool enabled)
{
    store().setValue("clientPatches/" + id, enabled);
}

QString language()
{
    return store().value("General/language").toString();
}

void setLanguage(const QString &code)
{
    store().setValue("General/language", code);
}

QString theme()
{
    return store().value("General/theme").toString();
}

void setTheme(const QString &theme)
{
    store().setValue("General/theme", theme);
}

QString style()
{
    return store().value("General/style").toString();
}

void setStyle(const QString &style)
{
    store().setValue("General/style", style);
}

QString protonPath()
{
    return store().value("runtime/protonPath").toString();
}

void setProtonPath(const QString &path)
{
    store().setValue("runtime/protonPath", path);
}

bool askMapClientVersion()
{
    return store().value("archive/askMapClientVersion", true).toBool();
}

void setAskMapClientVersion(bool enabled)
{
    store().setValue("archive/askMapClientVersion", enabled);
}

}

QString GameServer::addressOf(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (Tunnel::isAddress(trimmed)) return Tunnel::address(Tunnel::code(trimmed));
    const QUrl url(trimmed);
    if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty()
        || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() || url.port() == 0
        || (!url.path().isEmpty() && url.path() != "/"))
        return {};
    return url.toString(QUrl::RemovePath | QUrl::StripTrailingSlash);
}

bool GameServer::accepts(const QString &version) const
{
    if (clients.isEmpty()) return true;
    const QVersionNumber number = QVersionNumber::fromString(version);
    for (const QString &entry : clients) {
        const QStringList range = entry.split('-');
        const QVersionNumber low = QVersionNumber::fromString(range.value(0).trimmed());
        const QVersionNumber high = QVersionNumber::fromString(range.value(1).trimmed());
        if (range.size() == 2 && !low.isNull() && !high.isNull()) {
            if (!number.isNull() && low <= number && number <= high) return true;
        } else if (entry.trimmed() == version) {
            return true;
        }
    }
    return false;
}
