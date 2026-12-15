#include "clientpatches.h"
#include "gameruntime.h"
#include "paths.h"
#include "serverfeatures.h"
#include "settings.h"
#include "singleinstance.h"
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostInfo>
#include <QUdpSocket>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSaveFile>
#include <QUrlQuery>
#include <QtEndian>
#include <cstring>

static constexpr int ContentTimeout = 3000;
static constexpr int PatchTimeout = 60000;
static constexpr int NothingToChange = 3;
static constexpr quint32 CompressionMask = 0x3F;
static constexpr int MaxCacheName = 100;
static constexpr int ProbeAttempts = 3;
static constexpr int ProbeWaitMs = 700;
static constexpr quint16 PeMachine64 = 0x8664;

namespace {

const QString SeveralWindows = "several-windows";
const QString SoundEmitterList = "sound-emitter-list";
const QString ServerThemes = "server-themes";
const QString FreshBundles = "fresh-bundles";
const QString ColossusLaser = "colossus-laser";
const QString WorldSwitch = "world-switch";
const QString Tcp = "tcp";
const QString ServerTeleport = "teleport";
const QString Camera = "camera";
const QString LowLatency = "low-latency";
const QString UseIcon = "use-icon";
const QString ResizableWindow = "resizable-window";
const QString Mods = "mods";
const QString ModLoader = "okmod.dll";
const QString Scripts = "scripts";
const QString ScriptsMod = "scripts.dll";
const QString ModShim = "OkModShim.dll";
const QString Narrow = "x86";
const QByteArray ShimReference = "OkModShim";
const QByteArray SingleInstanceKey = "single-instance=";
const QByteArray UdpProbe = "OKUDP?";
const QByteArray Applied = "client fix: applied ";
const QByteArray ThemesUnchanged = "themes unchanged";

QString unityCache(const QString &instancePath) {
    const QDir instance(instancePath);
    for (const QString &folder : instance.entryList({"*_Data"}, QDir::Dirs)) {
        QFile info(instance.filePath(folder + "/app.info"));
        if (!info.open(QIODevice::ReadOnly)) continue;
        const QStringList lines = QString::fromUtf8(info.readAll()).split('\n');
        if (lines.size() < 2 || lines[0].trimmed().isEmpty() || lines[1].trimmed().isEmpty()) continue;
        return GameRuntime::gameHome() + "/AppData/LocalLow/Unity/" + lines[0].trimmed() + "_" + lines[1].trimmed();
    }
    return {};
}

bool cacheName(const QString &name) {
    return !name.isEmpty() && name.size() <= MaxCacheName && !name.startsWith('.')
        && !name.contains('/') && !name.contains('\\') && !name.contains(':');
}

QStringList names(const QJsonArray &values) {
    QStringList list;
    for (const QJsonValue &value : values)
        if (cacheName(value.toString())) list << value.toString();
    return list;
}

int dropReplaced(const QString &instancePath, const QJsonArray &replaced) {
    const QString cache = unityCache(instancePath);
    if (cache.isEmpty()) return 0;

    QFile record(QDir(Paths::data()).filePath("replaced-bundles.json"));
    QStringList dropped = names(replaced);
    if (record.open(QIODevice::ReadOnly)) {
        dropped << names(QJsonDocument::fromJson(record.readAll()).array());
        record.close();
    }
    dropped.removeDuplicates();
    int removed = 0;
    for (const QString &name : dropped) {
        QDir folder(cache + "/" + name);
        if (folder.exists() && folder.removeRecursively()) removed++;
    }

    if (record.open(QIODevice::WriteOnly | QIODevice::Truncate))
        record.write(QJsonDocument(QJsonArray::fromStringList(names(replaced))).toJson(QJsonDocument::Compact));
    return removed;
}

QString dataFile(const QString &instancePath) {
    const QDir instance(instancePath);
    for (const QString &folder : instance.entryList({"*_Data"}, QDir::Dirs)) {
        const QString file = instance.filePath(folder + "/data.unity3d");
        if (QFile::exists(file)) return file;
    }
    return {};
}

bool patched(const QString &file) {
    QFile archive(file);
    if (!archive.open(QIODevice::ReadOnly)) return false;
    const QByteArray head = archive.read(128);
    int at = head.indexOf('\0') + 1 + 4;
    at = head.indexOf('\0', at) + 1;
    at = head.indexOf('\0', at) + 1;
    if (at <= 0 || at + 20 > head.size()) return false;
    const quint32 flags = qFromBigEndian<quint32>(head.constData() + at + 16);
    return (flags & CompressionMask) == 0;
}

bool replace(const QString &from, const QString &to) {
    const QString temporary = to + ".tmp";
    QFile::remove(temporary);
    if (!QFile::copy(from, temporary)) return false;
    if (QFile::exists(to) && !QFile::remove(to)) {
        QFile::remove(temporary);
        return false;
    }
    return QFile::rename(temporary, to);
}

QJsonObject content(const QString &serverUrl, const QString &version) {
    QUrl url(serverUrl + "/api/content");
    QUrlQuery query;
    query.addQueryItem("client", version);
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(ContentTimeout);

    QNetworkAccessManager net;
    QNetworkReply *reply = net.get(request);
    QEventLoop wait;
    QObject::connect(reply, &QNetworkReply::finished, &wait, &QEventLoop::quit);
    wait.exec(QEventLoop::ExcludeUserInputEvents);
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) return {};
    return QJsonDocument::fromJson(reply->readAll()).object();
}

int serverTool(const QStringList &arguments, const QByteArray &input = {}, QByteArray *output = nullptr) {
    QProcess process;
    process.setProgram(GameRuntime::serverProgram());
    process.setArguments(arguments);
    process.setWorkingDirectory(Paths::serverData());
    process.setProcessChannelMode(QProcess::MergedChannels);
    GameRuntime::prepare(&process);
    process.start();
    process.write(input);
    process.closeWriteChannel();
    const int code = process.waitForFinished(PatchTimeout) && process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    const QByteArray printed = process.readAll();
    if (output) *output = printed;
    if (code != 0 && code != NothingToChange) qWarning("Client %s failed: %s", qPrintable(arguments.value(1)), printed.constData());
    return code;
}

QString playerSettingsFile(const QString &instancePath) {
    const QDir instance(instancePath);
    for (const QString &folder : instance.entryList({"*_Data"}, QDir::Dirs)) {
        for (const QString &name : {QStringLiteral("globalgamemanagers"), QStringLiteral("mainData")}) {
            const QString file = instance.filePath(folder + "/" + name);
            if (QFile::exists(file)) return file;
        }
    }
    return {};
}

struct PlayerSettingsSlice {
    QString unityVersion;
    qint64 offset = -1;
    qint64 size = 0;
};

PlayerSettingsSlice findPlayerSettings(const QByteArray &bytes) {
    if (bytes.size() < 20) return {};
    const char *raw = bytes.constData();
    const quint32 format = qFromBigEndian<quint32>(raw + 8);
    if (format < 9 || format > 30) return {};

    qint64 dataOffset = 0;
    bool bigEndian = false;
    qint64 pos = 20;
    if (format >= 22) {
        if (bytes.size() < 48) return {};
        dataOffset = qFromBigEndian<qint64>(raw + 32);
        bigEndian = raw[40] != 0;
        pos = 48;
    } else {
        dataOffset = qFromBigEndian<quint32>(raw + 12);
        bigEndian = raw[16] != 0;
    }
    if (dataOffset < 0 || dataOffset > bytes.size()) return {};

    auto readU16 = [&](quint16 &out) -> bool {
        if (pos + 2 > bytes.size()) return false;
        out = bigEndian ? qFromBigEndian<quint16>(raw + pos) : qFromLittleEndian<quint16>(raw + pos);
        pos += 2;
        return true;
    };
    auto readU32 = [&](quint32 &out) -> bool {
        if (pos + 4 > bytes.size()) return false;
        out = bigEndian ? qFromBigEndian<quint32>(raw + pos) : qFromLittleEndian<quint32>(raw + pos);
        pos += 4;
        return true;
    };
    auto readI32 = [&](qint32 &out) -> bool {
        quint32 u = 0;
        if (!readU32(u)) return false;
        out = static_cast<qint32>(u);
        return true;
    };
    auto readU64 = [&](quint64 &out) -> bool {
        if (pos + 8 > bytes.size()) return false;
        out = bigEndian ? qFromBigEndian<quint64>(raw + pos) : qFromLittleEndian<quint64>(raw + pos);
        pos += 8;
        return true;
    };

    const qsizetype nul = bytes.indexOf('\0', pos);
    if (nul <= pos || nul - pos > 64) return {};
    const QString unityVersion = QString::fromLatin1(bytes.constData() + pos, nul - pos);
    pos = nul + 1;

    quint32 targetPlatform = 0;
    if (!readU32(targetPlatform)) return {};
    bool enableTypeTree = false;
    if (format >= 13) {
        if (pos + 1 > bytes.size()) return {};
        enableTypeTree = raw[pos++] != 0;
    }

    qint32 typeCount = 0;
    if (!readI32(typeCount) || typeCount < 0 || typeCount > 100000) return {};
    QList<qint32> types;
    types.reserve(typeCount);
    for (qint32 i = 0; i < typeCount; ++i) {
        qint32 classId = 0;
        if (!readI32(classId)) return {};
        if (format >= 16) pos += 1;
        if (format >= 17) pos += 2;
        if (format >= 13) {
            if ((format < 16 && classId < 0) || (format >= 16 && classId == 114)) pos += 16;
            pos += 16;
        }
        if (pos > bytes.size()) return {};
        if (enableTypeTree) {
            qint32 nodeCount = 0, strBufSize = 0;
            if (!readI32(nodeCount) || !readI32(strBufSize) || nodeCount < 0 || strBufSize < 0) return {};
            const qint64 nodeSize = format >= 19 ? 32 : 24;
            if (qint64(nodeCount) > (bytes.size() - pos) / nodeSize) return {};
            pos += qint64(nodeCount) * nodeSize;
            if (strBufSize > bytes.size() - pos) return {};
            pos += strBufSize;
            if (format >= 21) {
                qint32 depCount = 0;
                if (!readI32(depCount) || depCount < 0 || qint64(depCount) > (bytes.size() - pos) / 4) return {};
                pos += qint64(depCount) * 4;
            }
        }
        types.append(classId);
    }

    qint32 objectCount = 0;
    if (!readI32(objectCount) || objectCount < 0 || objectCount > 1000000) return {};
    for (qint32 i = 0; i < objectCount; ++i) {
        if (format >= 14) {
            pos = (pos + 3) & ~qint64(3);
            pos += 8;
        } else {
            pos += 4;
        }
        if (pos > bytes.size()) return {};

        qint64 byteStart = 0;
        if (format >= 22) {
            quint64 u = 0;
            if (!readU64(u) || u > quint64(bytes.size())) return {};
            byteStart = qint64(u);
        } else {
            quint32 u = 0;
            if (!readU32(u)) return {};
            byteStart = qint64(u);
        }
        quint32 byteSize = 0;
        qint32 typeId = 0;
        if (!readU32(byteSize) || !readI32(typeId)) return {};

        qint32 classId = 0;
        if (format < 16) {
            quint16 cid = 0;
            if (!readU16(cid)) return {};
            classId = cid;
            pos += 2;
        } else {
            if (typeId < 0 || typeId >= types.size()) return {};
            classId = types[typeId];
        }
        if (format == 15 || format == 16) pos += 1;
        if (pos > bytes.size()) return {};

        if (classId == 129) {
            if (byteStart < 0 || byteSize == 0 || dataOffset + byteStart + qint64(byteSize) > bytes.size()) return {};
            return {unityVersion, dataOffset + byteStart, qint64(byteSize)};
        }
    }
    return {};
}

qint64 findResizableWindowOffset(const QByteArray &bytes, const PlayerSettingsSlice &ps) {
    if (ps.offset < 0 || ps.size < 128) return -1;
    const QStringList parts = ps.unityVersion.split('.');
    if (parts.size() < 2) return -1;
    bool okMajor = false, okMinor = false;
    const int major = parts[0].toInt(&okMajor);
    const int minor = parts[1].toInt(&okMinor);
    if (!okMajor || !okMinor) return -1;
    int patch = 0;
    if (parts.size() > 2)
        for (const QChar c : parts[2]) {
            if (!c.isDigit()) break;
            patch = patch * 10 + c.digitValue();
        }

    int rwDelta = -1;
    int catDelta = -1;
    int drdDelta = -1;
    if (major == 5 && minor >= 1 && minor <= 3) {
        rwDelta = minor == 3 && patch >= 8 ? 35 : 34;
        drdDelta = 12;
    } else if (major == 5 && minor == 4) {
        rwDelta = 39;
        drdDelta = 16;
    } else if (major == 5 && minor == 5) {
        rwDelta = 38;
        drdDelta = 16;
    } else if (major == 5 && minor == 6) {
        rwDelta = 38;
        catDelta = 40;
        drdDelta = 16;
    } else if (major == 2017 || (major == 2018 && (minor == 2 || minor == 3))) {
        rwDelta = 49;
        catDelta = 52;
        drdDelta = 12;
    } else if (major == 2018 && minor == 4) {
        rwDelta = 45;
        catDelta = 48;
        drdDelta = 8;
    } else if (major >= 2019 && major <= 2021) {
        rwDelta = 70;
        catDelta = 72;
    } else if (major == 2022) {
        rwDelta = 67;
        catDelta = 72;
    } else {
        return -1;
    }

    const QByteArray anchorNeedle(8, '\xFF');
    const char *blob = bytes.constData() + ps.offset;
    qint64 found = -1;
    for (qint64 anchor = 64; anchor + rwDelta + 2 <= ps.size; anchor += 4) {
        if (memcmp(blob + anchor, anchorNeedle.constData(), 8) != 0) continue;
        if (drdDelta >= 0) {
            const qint32 drd = qFromLittleEndian<qint32>(blob + anchor + drdDelta);
            if (drd < 0 || drd > 2) continue;
        }
        const quint8 prevBool = quint8(blob[anchor + rwDelta - 1]);
        const quint8 rwBool = quint8(blob[anchor + rwDelta]);
        const quint8 nextBool = quint8(blob[anchor + rwDelta + 1]);
        if (prevBool > 1 || rwBool > 1 || nextBool > 1) continue;

        if (catDelta >= 0) {
            if (anchor + catDelta + 4 > ps.size) continue;
            bool padOk = true;
            for (qint64 p = anchor + rwDelta + 2; p < anchor + catDelta; ++p) {
                if (blob[p] != 0) { padOk = false; break; }
            }
            if (!padOk) continue;
            const quint32 catLen = qFromLittleEndian<quint32>(blob + anchor + catDelta);
            if (catLen > 64 || anchor + catDelta + 4 + qint64(catLen) > ps.size) continue;
            bool asciiOk = true;
            for (quint32 k = 0; k < catLen; ++k) {
                const unsigned char ch = static_cast<unsigned char>(blob[anchor + catDelta + 4 + k]);
                if (ch < 0x20 || ch > 0x7E) { asciiOk = false; break; }
            }
            if (!asciiOk) continue;
        }

        if (found >= 0) return -1;
        found = ps.offset + anchor + rwDelta;
    }
    return found;
}

QString patchResizableWindow(const QString &instancePath, bool enabled) {
    const QString file = playerSettingsFile(instancePath);
    if (file.isEmpty()) return {};
    const QString name = QFileInfo(file).fileName();
    const QString original = file + ".original";
    if (!enabled) {
        if (!QFile::exists(original) || !replace(original, file)) return {};
        QFile::remove(original);
        return QCoreApplication::translate("ClientPatches", "put the original %1 back").arg(name);
    }

    const QString sourcePath = QFile::exists(original) ? original : file;
    QFile sourceFile(sourcePath);
    if (!sourceFile.open(QIODevice::ReadOnly)) return {};
    QByteArray bytes = sourceFile.readAll();
    sourceFile.close();

    const PlayerSettingsSlice ps = findPlayerSettings(bytes);
    const qint64 offset = findResizableWindowOffset(bytes, ps);
    if (offset < 0 || quint8(bytes[offset]) != 0) return {};

    if (QFile::exists(original)) {
        QFile current(file);
        if (current.open(QIODevice::ReadOnly) && current.size() == bytes.size() && current.seek(offset)) {
            char value = 0;
            if (current.read(&value, 1) == 1 && value == 1)
                return QCoreApplication::translate("ClientPatches", "the game window can be resized and maximized");
        }
    } else if (!QFile::copy(file, original)) {
        return {};
    }

    bytes[offset] = 1;
    const QString staged = file + ".new";
    QFile::remove(staged);
    QFile out(staged);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size()) {
        out.close();
        QFile::remove(staged);
        return {};
    }
    out.close();
    const bool swapped = replace(staged, file);
    QFile::remove(staged);
    if (!swapped) return {};
    return QCoreApplication::translate("ClientPatches", "the game window can be resized and maximized");
}

qint64 findMaximizeFullscreenJump(const QByteArray &raw) {
    if (!raw.contains("MaximizedWindow is not currently supported on Windows")) return -1;
    const auto *b = reinterpret_cast<const quint8 *>(raw.constData());
    const qsizetype n = raw.size();
    qint64 match = -1;

    for (qsizetype i = 0; i + 40 < n; ++i) {
        qsizetype p = i;
        bool rex = false;
        if (b[p] == 0x41) { rex = true; ++p; }
        if (b[p] != 0x83 || (b[p + 1] & 0xF8) != 0xF8 || b[p + 2] != 0x01) continue;
        const quint8 regModRm = b[p + 1];
        p += 3;
        if (b[p] != 0x75) continue;
        const quint8 skipMin = b[p + 1];
        if (skipMin != 0x0C && skipMin != 0x09) continue;
        p += 2;
        if (b[p] != 0xC6 || b[p + 1] != 0x05 || b[p + 6] != 0x01) continue;
        p += 7;
        if (skipMin == 0x0C) {
            if (b[p] != 0xE9) continue;
            p += 5;
        } else {
            if (b[p] != 0xEB) continue;
            p += 2;
        }
        if (p + 20 > n) continue;
        if (rex) {
            if (b[p] != 0x41) continue;
            ++p;
        }
        if (b[p] != 0x83 || b[p + 1] != regModRm || b[p + 2] != 0x02) continue;
        p += 3;
        const qint64 jumpOff = p;
        if (b[p] != 0x75 || b[p + 1] < 0x0E || b[p + 1] > 0x28) continue;
        p += 2;
        if (b[p] != 0xE8) continue;
        p += 5;
        const bool testOk = (b[p] == 0x85 && b[p + 1] == 0xC0 && b[p + 2] == 0x74) ||
                            (b[p] == 0x48 && b[p + 1] == 0x85 && b[p + 2] == 0xC0 && b[p + 3] == 0x74);
        if (!testOk) continue;

        if (match >= 0) return -1;
        match = jumpOff;
    }
    return match;
}

QString patchMaximizeToWindowed(const QString &instancePath, bool enabled) {
    QString file = instancePath + "/UnityPlayer.dll";
    if (!QFile::exists(file)) file = instancePath + "/kogama.exe";
    if (!QFile::exists(file)) file = instancePath + "/KoGaMa.exe";
    if (!QFile::exists(file)) return {};
    const QString original = file + ".original";

    if (!enabled) {
        if (!QFile::exists(original)) return {};
        if (!replace(original, file)) return {};
        QFile::remove(original);
        return {};
    }

    const QString sourcePath = QFile::exists(original) ? original : file;
    QFile sourceFile(sourcePath);
    if (!sourceFile.open(QIODevice::ReadOnly)) return {};
    QByteArray bytes = sourceFile.readAll();
    sourceFile.close();

    const qint64 offset = findMaximizeFullscreenJump(bytes);
    if (offset < 0) return {};

    if (QFile::exists(original)) {
        QFile current(file);
        if (current.open(QIODevice::ReadOnly) && current.size() == bytes.size() && current.seek(offset)) {
            char value = 0;
            if (current.read(&value, 1) == 1 && quint8(value) == 0xEB)
                return QCoreApplication::translate("ClientPatches", "maximize stays windowed instead of switching to fullscreen");
        }
    } else if (!QFile::copy(file, original)) {
        return {};
    }

    bytes[offset] = char(0xEB);
    const QString staged = file + ".new";
    QFile::remove(staged);
    QFile out(staged);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size()) {
        out.close();
        QFile::remove(staged);
        return {};
    }
    out.close();
    const bool swapped = replace(staged, file);
    QFile::remove(staged);
    if (!swapped) return {};
    return QCoreApplication::translate("ClientPatches", "maximize stays windowed instead of switching to fullscreen");
}

QString sharedAssets(const QString &instancePath) {
    const QDir instance(instancePath);
    for (const QString &folder : instance.entryList({"*_Data"}, QDir::Dirs)) {
        const QString file = instance.filePath(folder + "/sharedassets0.assets");
        if (QFile::exists(file)) return file;
    }
    return {};
}

bool differs(const QString &file, const QString &original) {
    return QFile::exists(original) && QFileInfo(original).size() != QFileInfo(file).size();
}

QStringList gameData(const QString &instancePath, const QJsonArray &sounds, const QJsonArray &themes, bool *themed) {
    *themed = false;
    const QString data = dataFile(instancePath);
    const QString file = data.isEmpty() ? sharedAssets(instancePath) : data;
    if (file.isEmpty()) return {};
    const QString name = QFileInfo(file).fileName();
    const QString original = file + ".original";
    const QJsonArray soundList = data.isEmpty() ? QJsonArray() : sounds;

    auto restore = [&]() -> QStringList {
        if (differs(file, original) && replace(original, file))
            return {QCoreApplication::translate("ClientPatches", "put the original %1 back").arg(name)};
        return {};
    };
    if (soundList.isEmpty() && themes.isEmpty()) return restore();

    if (!data.isEmpty() && !patched(data) && differs(data, original)) QFile::remove(original);
    if (!QFile::exists(original) && !QFile::copy(file, original)) return {};

    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    QByteArray output;
    const QJsonObject content{{"sounds", soundList}, {"themes", themes}};
    const int result = serverTool({"client", "patch", original, "-", file}, QJsonDocument(content).toJson(QJsonDocument::Compact), &output);
    QGuiApplication::restoreOverrideCursor();
    if (result == NothingToChange) return restore();
    if (result != 0) {
        restore();
        return {QCoreApplication::translate("ClientPatches", "could not add the server's sounds and themes to %1, the game keeps its own").arg(name)};
    }

    QStringList notes;
    if (!soundList.isEmpty())
        notes << QCoreApplication::translate("ClientPatches", "added %n server sound(s) to the Sound Emitter list in data.unity3d", nullptr, int(soundList.size()));
    *themed = !themes.isEmpty() && !output.contains(ThemesUnchanged);
    if (*themed) notes << QCoreApplication::translate("ClientPatches", "added the server's themes to the theme list in %1").arg(name);
    return notes;
}

QString managedAssembly(const QString &instancePath) {
    const QDir instance(instancePath);
    for (const QString &folder : instance.entryList({"*_Data"}, QDir::Dirs)) {
        const QString file = instance.filePath(folder + "/Managed/Assembly-CSharp.dll");
        if (QFile::exists(file)) return file;
    }
    return {};
}

QString gameAssembly(const QString &instancePath) {
    const QString file = QDir(instancePath).filePath("GameAssembly.dll");
    return QFile::exists(file) ? file : QString();
}

QString bootConfig(const QString &instancePath) {
    const QDir instance(instancePath);
    for (const QString &folder : instance.entryList({"*_Data"}, QDir::Dirs)) {
        const QString file = instance.filePath(folder + "/boot.config");
        if (QFile::exists(file)) return file;
    }
    return {};
}

QString oneWindowLock(const QString &instancePath, bool open) {
    const QString file = bootConfig(instancePath);
    if (file.isEmpty()) return {};
    const QString original = file + ".original";
    if (!open) {
        if (!QFile::exists(original) || !replace(original, file)) return {};
        QFile::remove(original);
        return QCoreApplication::translate("ClientPatches", "put the original boot.config back");
    }

    QFile config(file);
    if (!config.open(QIODevice::ReadOnly)) return {};
    const QList<QByteArray> lines = config.readAll().split('\n');
    config.close();
    QList<QByteArray> kept;
    for (const QByteArray &line : lines)
        if (!line.trimmed().startsWith(SingleInstanceKey)) kept << line;
    if (kept.size() == lines.size()) return {};
    if (!QFile::exists(original) && !QFile::copy(file, original)) return {};

    QSaveFile changed(file);
    if (!changed.open(QIODevice::WriteOnly) || changed.write(kept.join('\n')) < 0 || !changed.commit()) return {};
    return QCoreApplication::translate("ClientPatches", "took the one window lock out of boot.config");
}

bool is64Bit(const QString &file) {
    QFile binary(file);
    if (!binary.open(QIODevice::ReadOnly)) return false;
    const QByteArray head = binary.read(4096);
    if (head.size() < 0x40) return false;
    const qint32 pe = qFromLittleEndian<qint32>(head.constData() + 0x3C);
    return pe > 0 && pe + 6 <= head.size() && qFromLittleEndian<quint16>(head.constData() + pe + 4) == PeMachine64;
}

bool sameBytes(const QString &first, const QString &second) {
    QFile a(first), b(second);
    if (!a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly) || a.size() != b.size()) return false;
    return a.readAll() == b.readAll();
}

bool copyIfChanged(const QString &from, const QString &to) {
    return sameBytes(from, to) || replace(from, to);
}

QStringList ownMods(bool wide) {
    const QDir source(Paths::mods());
    QStringList mods;
    for (const QString &mod : source.entryList({"*.dll"}, QDir::Files))
        if (is64Bit(source.filePath(mod)) == wide) mods << mod;
    return mods;
}

QString bundled(const QString &name, bool wide) {
    const QDir server(Paths::server());
    return wide ? server.filePath(name) : server.filePath(Narrow + "/" + name);
}

bool serverScripts(const std::optional<QStringList> &features, bool wide) {
    return features && features->contains(Scripts) && QFile::exists(bundled(ScriptsMod, wide));
}

bool stageLoader(const QString &instancePath, bool wide) {
    const QString loader = bundled(ModLoader, wide);
    return QFile::exists(loader) && copyIfChanged(loader, QDir(instancePath).filePath(ModLoader));
}

bool stageShim(const QString &assembly) {
    const QString shim = QDir(Paths::server()).filePath(ModShim);
    return QFile::exists(shim) && copyIfChanged(shim, QFileInfo(assembly).dir().filePath(ModShim));
}

QString stageMods(const QString &instancePath, const QString &code, bool on, bool scripts, bool wide) {
    const QDir instance(instancePath);
    QDir staged(instance.filePath("mods"));
    if (!on) {
        if (!QFile::exists(instance.filePath(ModLoader)) && !staged.exists()) return {};
        QFile binary(code);
        if (binary.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = binary.readAll();
            if (bytes.contains(ModLoader.toLatin1() + '\0') || bytes.contains(ShimReference)) return {};
        }
        QFile::remove(instance.filePath(ModLoader));
        staged.removeRecursively();
        return QCoreApplication::translate("ClientPatches", "took okmod.dll and the mods out of the game");
    }

    const QDir source(Paths::mods());
    const QStringList own = ownMods(wide);
    const bool bundledScripts = scripts && !own.contains(ScriptsMod, Qt::CaseInsensitive);
    staged.mkpath(".");
    for (const QString &old : staged.entryList({"*.dll"}, QDir::Files))
        if (!own.contains(old, Qt::CaseInsensitive) && !(bundledScripts && old.compare(ScriptsMod, Qt::CaseInsensitive) == 0)) staged.remove(old);
    int loaded = 0;
    for (const QString &mod : own)
        if (copyIfChanged(source.filePath(mod), staged.filePath(mod))) loaded++;
    const QString mods = QCoreApplication::translate("ClientPatches", "the game loads okmod.dll with %n mod(s) from the launcher's mods folder", nullptr, loaded);
    if (!bundledScripts || !copyIfChanged(bundled(ScriptsMod, wide), staged.filePath(ScriptsMod))) return mods;
    const QString lua = QCoreApplication::translate("ClientPatches", "the game loads the scripts mod for this server's Lua scripts");
    return loaded ? mods + ", " + lua : lua;
}

QString fixCode(const QString &file, const QStringList &fixes, QStringList &applied) {
    const QString name = QFileInfo(file).fileName();
    const QString original = file + ".original";
    if (fixes.isEmpty()) {
        if (!QFile::exists(original) || !replace(original, file)) return {};
        QFile::remove(original);
        return QCoreApplication::translate("ClientPatches", "put the original %1 back").arg(name);
    }

    const bool fresh = !QFile::exists(original);
    if (fresh && !QFile::copy(file, original)) return {};
    QByteArray output;
    const int result = serverTool(QStringList{"client", "fix", original, file} + fixes, {}, &output);
    if (result == 0) {
        for (const QByteArray &line : output.split('\n'))
            if (line.trimmed().startsWith(Applied)) applied << QString::fromUtf8(line.trimmed().mid(Applied.size()));
        return {};
    }
    if (result == NothingToChange) {
        if (fresh || replace(original, file)) QFile::remove(original);
        return {};
    }
    return QCoreApplication::translate("ClientPatches", "could not patch %1, the game keeps its own").arg(name);
}

bool udpReaches(const QString &serverUrl, int port) {
    const QHostInfo host = QHostInfo::fromName(QUrl(serverUrl).host());
    if (port <= 0 || host.addresses().isEmpty()) return true;
    QUdpSocket socket;
    for (int attempt = 0; attempt < ProbeAttempts; ++attempt) {
        socket.writeDatagram(UdpProbe, host.addresses().first(), quint16(port));
        if (!socket.waitForReadyRead(ProbeWaitMs)) continue;
        while (socket.hasPendingDatagrams()) {
            QByteArray reply(int(socket.pendingDatagramSize()), Qt::Uninitialized);
            socket.readDatagram(reply.data(), reply.size());
            if (reply == UdpProbe) return true;
        }
    }
    return false;
}

QString describe(const QString &fix) {
    if (fix == ColossusLaser) return QCoreApplication::translate("ClientPatches", "wrapped GodzillaLaser.OnUnequip in Assembly-CSharp.dll in a try block");
    if (fix == WorldSwitch) return QCoreApplication::translate("ClientPatches", "the game can switch worlds without restarting");
    if (fix == Tcp) return QCoreApplication::translate("ClientPatches", "the game connects over TCP, because its UDP traffic does not reach this server");
    if (fix == ServerTeleport) return QCoreApplication::translate("ClientPatches", "the server can move your avatar at once");
    if (fix == Camera) return QCoreApplication::translate("ClientPatches", "the camera no longer leaves only the sky after it touches a wall");
    if (fix == LowLatency) return QCoreApplication::translate("ClientPatches", "other players show up 150 ms behind instead of 600 ms");
    if (fix == UseIcon) return QCoreApplication::translate("ClientPatches", "the game no longer closes when it hides the E icon of an interface that is gone");
    return fix;
}

}

const QList<ClientPatch> &ClientPatches::all() {
    static const QList<ClientPatch> patches = {
        {SeveralWindows, QCoreApplication::translate("ClientPatches", "Several game windows"),
         QCoreApplication::translate("ClientPatches", "Closes the lock that keeps a game version to one window, so another window can start. On versions with a "
             "kogama_Data/boot.config it also takes the single-instance line out of it, so a game left running in the background "
             "cannot keep the next one from starting. The original stays as boot.config.original and comes back when this is off.")},
        {ResizableWindow, QCoreApplication::translate("ClientPatches", "Resizable and maximizable window"),
         QCoreApplication::translate("ClientPatches",
             "Enables window resizing and the maximize button on older KoGaMa versions that were built with a fixed window size, "
             "by setting resizableWindow in kogama_Data/globalgamemanagers or mainData. "
             "The original stays as .original next to it and comes back when this is off.")},
        {SoundEmitterList, QCoreApplication::translate("ClientPatches", "Server sounds in the Sound Emitter list"),
         QCoreApplication::translate("ClientPatches",
             "Adds the server's own sounds to the Sound Emitter list of 3.5 by rewriting kogama_Data/data.unity3d. "
             "The original stays as data.unity3d.original and comes back when the server has none or this is off.")},
        {ServerThemes, QCoreApplication::translate("ClientPatches", "Server themes"),
         QCoreApplication::translate("ClientPatches",
             "Adds the server's own sky themes to the theme menu and gives the game's themes the pictures the server replaced, "
             "by rewriting the theme list in kogama_Data/sharedassets0.assets, or in kogama_Data/data.unity3d on 3.5. "
             "The original stays as .original next to it and comes back when the server has none or this is off.")},
        {FreshBundles, QCoreApplication::translate("ClientPatches", "Fresh copies of replaced bundles"),
         QCoreApplication::translate("ClientPatches", "Removes the game's cached copies of bundles the server replaces, so the game downloads the server's version.")},
        {ColossusLaser, QCoreApplication::translate("ClientPatches", "Colossus laser fix"),
         QCoreApplication::translate("ClientPatches",
             "Wraps GodzillaLaser.OnUnequip in kogama_Data/Managed/Assembly-CSharp.dll in a try block, so 1.47 to 1.92 stop breaking "
             "when someone leaves the Colossus. The original stays as Assembly-CSharp.dll.original and comes back when this is off.")},
        {WorldSwitch, QCoreApplication::translate("ClientPatches", "World switching"),
         QCoreApplication::translate("ClientPatches",
             "Lets a server send you to another world without closing the game: when the server asks the game to sign in again, it cleans up "
             "and loads itself into the new world. Rewrites MVGameControllerBase.TryReauth and turns off HackingToolDetector in "
             "kogama_Data/Managed/Assembly-CSharp.dll, or in GameAssembly.dll on IL2CPP versions. "
             "The original stays as .original next to it and comes back when this is off.")},
        {Tcp, QCoreApplication::translate("ClientPatches", "TCP when UDP is blocked"),
         QCoreApplication::translate("ClientPatches",
             "Before joining a server that offers it, the launcher checks whether the game's UDP traffic gets through. When your network or VPN "
             "blocks it, the game connects over TCP for that launch instead, like a website. Rewrites how MVNetworkGame opens its connection "
             "in kogama_Data/Managed/Assembly-CSharp.dll, or in GameAssembly.dll on IL2CPP versions. "
             "The original stays as .original next to it and comes back on the next launch over UDP.")},
        {ServerTeleport, QCoreApplication::translate("ClientPatches", "Server teleport"),
         QCoreApplication::translate("ClientPatches",
             "Lets the server move your avatar at once, without the hidden vehicles and teleporters it uses otherwise: when the server sends "
             "your own avatar a teleport, the game puts it there. Adds a check after MVNetworkGame.OnUpdateWorldObjectEvent reads a "
             "transform in kogama_Data/Managed/Assembly-CSharp.dll, or in GameAssembly.dll on IL2CPP versions, where the check goes "
             "in place of an OnDrawGizmos the game never calls. The original stays as .original next to it and comes back when this is off.")},
        {Camera, QCoreApplication::translate("ClientPatches", "Camera fix"),
         QCoreApplication::translate("ClientPatches",
             "Keeps the camera of 1.8 to 1.32.3 from breaking when it touches a wall, mostly on edges and far from the middle of the world, "
             "where only the sky stayed on screen until a respawn. Clamps the square root in PlaymodeCamera like the game itself did from 1.32.4, "
             "in kogama_Data/Managed/Assembly-CSharp.dll, or in the Assembly-CSharp.dll inside the .unityweb of web player versions. "
             "The original stays as .original next to it and comes back when this is off.")},
        {LowLatency, QCoreApplication::translate("ClientPatches", "Low latency"),
         QCoreApplication::translate("ClientPatches",
             "Shows other players and what they move 150 ms behind instead of 600 ms, closer to a real-time game. The game sends your own "
             "movement 30 times a second instead of 5 and talks to the server up to 100 times a second instead of 14. Only on servers that "
             "offer it, because they have to time what they send for the shorter delay. Changes TransformNetworkManager, MVNetworkReporter and "
             "MVNetworkGame.Service in kogama_Data/Managed/Assembly-CSharp.dll, or in GameAssembly.dll on IL2CPP versions. "
             "The original stays as .original next to it and comes back when this is off.")},
        {UseIcon, QCoreApplication::translate("ClientPatches", "E icon fix"),
         QCoreApplication::translate("ClientPatches",
             "Keeps the game from closing when it tries to hide the E icon after the interface it belongs to is gone, which 3.5 does every "
             "frame on the death screen until it gives up and reloads. Makes DesktopPlayModeController.HideEUseIcon skip an icon that no "
             "longer exists in GameAssembly.dll, or wraps it in a try block in kogama_Data/Managed/Assembly-CSharp.dll. "
             "The original stays as .original next to it and comes back when this is off.")},
        {Mods, QCoreApplication::translate("ClientPatches", "Mods"),
         QCoreApplication::translate("ClientPatches",
             "Loads the mods you put in the mods folder in the launcher's data folder into the game, and the launcher's own scripts mod "
             "when the server has Lua scripts for its players. Adds okmod.dll to the imports of GameAssembly.dll with hooks the mods use, "
             "or the same hooks to kogama_Data/Managed/Assembly-CSharp.dll on versions before IL2CPP, and puts okmod.dll and the mods "
             "built for the game's 32 or 64 bits next to the game. A scripts.dll of your own in the mods folder takes the place of the launcher's. "
             "While the folder has no mods and the server no scripts, the game stays as it is. "
             "The original stays as .original next to it and comes back when this is off or nothing needs it.")},
    };
    return patches;
}

QStringList ClientPatches::apply(const QString &instancePath, const QString &serverUrl, const QString &version, const std::optional<QStringList> &features,
    QStringList *active, QString *themes, bool tunneled) {
    QStringList notes;
    const bool windows = Settings::clientPatch(SeveralWindows);
    if (const QString note = oneWindowLock(instancePath, windows); !note.isEmpty()) notes << note;
    if (windows)
        if (const int released = SingleInstance::release(Paths::instances()); released > 0)
            notes << QCoreApplication::translate("ClientPatches", "closed the one window lock in %n running game(s)", nullptr, released);
    const bool resizable = Settings::clientPatch(ResizableWindow);
    if (const QString note = patchResizableWindow(instancePath, resizable); !note.isEmpty())
        notes << note;
    if (const QString note = patchMaximizeToWindowed(instancePath, resizable); !note.isEmpty())
        notes << note;

    const bool sounds = Settings::clientPatch(SoundEmitterList);
    const bool skies = Settings::clientPatch(ServerThemes);
    const bool fresh = Settings::clientPatch(FreshBundles);
    const QJsonObject served = (sounds || skies || fresh) && ServerFeatures::allows(features, "content") ? content(serverUrl, version) : QJsonObject();
    if (fresh)
        if (const int removed = dropReplaced(instancePath, served.value("replaced").toArray()); removed > 0)
            notes << QCoreApplication::translate("ClientPatches", "removed %n cached bundle(s) the server replaces", nullptr, removed);
    bool themed = false;
    notes << gameData(instancePath, sounds ? served.value("sounds").toArray() : QJsonArray(), skies ? served.value("themes").toArray() : QJsonArray(), &themed);
    QStringList fixes;
    if (Settings::clientPatch(ColossusLaser)) fixes << ColossusLaser;
    if (Settings::clientPatch(WorldSwitch)) fixes << WorldSwitch;
    if (Settings::clientPatch(ServerTeleport)) fixes << ServerTeleport;
    if (Settings::clientPatch(Camera)) fixes << Camera;
    if (Settings::clientPatch(LowLatency) && features && features->contains(LowLatency)) fixes << LowLatency;
    if (Settings::clientPatch(UseIcon)) fixes << UseIcon;
    if (!tunneled && Settings::clientPatch(Tcp) && features && features->contains(Tcp) && !udpReaches(serverUrl, ServerFeatures::udpPort(serverUrl)))
        fixes << Tcp;
    QStringList applied;
    const bool mods = Settings::clientPatch(Mods);
    const QString native = gameAssembly(instancePath);
    if (const QString assembly = managedAssembly(instancePath); !assembly.isEmpty()) {
        QStringList managedFixes = fixes;
        const bool scripts = native.isEmpty() && serverScripts(features, false);
        if (mods && native.isEmpty() && (!ownMods(false).isEmpty() || scripts) && stageLoader(instancePath, false) && stageShim(assembly))
            managedFixes << Mods;
        if (const QString note = fixCode(assembly, managedFixes, applied); !note.isEmpty()) notes << note;
        if (native.isEmpty())
            if (const QString note = stageMods(instancePath, assembly, applied.contains(Mods), scripts, false); !note.isEmpty()) notes << note;
    }
    if (!native.isEmpty()) {
        const bool wide = is64Bit(native);
        QStringList nativeFixes;
        for (const QString &fix : {WorldSwitch, Tcp, ServerTeleport, LowLatency, UseIcon})
            if (fixes.contains(fix)) nativeFixes << fix;
        const bool scripts = serverScripts(features, wide);
        if (mods && (!ownMods(wide).isEmpty() || scripts) && stageLoader(instancePath, wide)) nativeFixes << Mods;
        if (const QString note = fixCode(native, nativeFixes, applied); !note.isEmpty()) notes << note;
        if (const QString note = stageMods(instancePath, native, applied.contains(Mods), scripts, wide); !note.isEmpty()) notes << note;
    }
    for (const QString &fix : applied)
        if (fix != Mods) notes << describe(fix);
    if (themed) applied << "themes";
    if (active) *active = applied;
    if (themes) *themes = themed ? served.value("themesVersion").toString() : QString();
    return notes;
}

QStringList ClientPatches::applyWeb(const QString &file) {
    QStringList fixes;
    for (const QString &fix : {ColossusLaser, WorldSwitch, ServerTeleport, Camera, UseIcon})
        if (Settings::clientPatch(fix)) fixes << fix;
    QStringList applied, notes;
    if (const QString note = fixCode(file, fixes, applied); !note.isEmpty()) notes << note;
    for (const QString &fix : applied) notes << describe(fix);
    return notes;
}
