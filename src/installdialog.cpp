#include "installdialog.h"
#include "regama.h"
#include "theme.h"
#include "ui_installdialog.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDateTime>
#include <QTimeZone>
#include <QHeaderView>
#include <QStandardItemModel>
#include <QTabBar>
#include <QDebug>
#include <algorithm>
#include <limits>

namespace {
constexpr int MaxListed = 3;
}

QString Version::title() const {
    return regama.isEmpty() ? version : Regama::title(regama);
}

InstallDialog::InstallDialog(const QByteArray &versionsJson, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::InstallDialog)
    , games(new QTabBar(this))
{
    ui->setupUi(this);
    setWindowIcon(Theme::icon(":/install.png"));
    games->setObjectName("gameTabs");
    games->setDrawBase(false);
    games->setExpanding(false);
    games->addTab("KoGaMa");
    games->addTab("Regama");
    ui->verticalLayout_3->insertWidget(0, games);
    loadVersions();
    const QList<Version> kogama = parse(versionsJson);
    const QList<Version> own = regama(versionsJson);
    populate(kogama);
    connect(games, &QTabBar::currentChanged, this, [this, kogama, own](int index) {
        ui->searchLineEdit->clear();
        populate(index == 0 ? kogama : own);
    });
}

InstallDialog::~InstallDialog()
{
    delete ui;
}

Version InstallDialog::selectedVersion() const {
    QModelIndex current = ui->versionsTreeView->currentIndex();
    if (!current.isValid()) return {};
    return versions[proxy->mapToSource(current).row()];
}

QList<Version> InstallDialog::selectedVersions() const {
    QList<int> rows;
    for (const QModelIndex &index : ui->versionsTreeView->selectionModel()->selectedRows())
        rows.append(proxy->mapToSource(index).row());
    std::sort(rows.begin(), rows.end());
    QList<Version> chosen;
    for (int row : std::as_const(rows)) chosen.append(versions[row]);
    if (chosen.isEmpty() && ui->versionsTreeView->currentIndex().isValid()) chosen.append(selectedVersion());
    return chosen;
}

QString InstallDialog::instanceName() const {
    QString name = ui->versionNameLineEdit->text().trimmed();
    return name.isEmpty() ? selectedVersion().title() : name;
}

void InstallDialog::onVersionSelected(const QModelIndex &current, const QModelIndex &previous) {
    if (!current.isValid()) return;
    showSelection();
}

void InstallDialog::showVersion(const Version &version) {
    ui->versionValue->setText(version.title());
    ui->releasedValue->setText(version.date);
    ui->unityValue->setText(version.unity);
    ui->backendValue->setText(version.backend);
    ui->downloadValue->setText(version.download);
    ui->installedValue->setText(version.installed);
    ui->shaValue->setText(version.sha);
    ui->versionNameLineEdit->setPlaceholderText(version.title());
}

void InstallDialog::showSelection() {
    const QList<Version> chosen = selectedVersions();
    ui->versionNameLineEdit->setEnabled(chosen.size() <= 1);
    if (chosen.size() == 1) showVersion(chosen.first());
    if (chosen.size() <= 1) return;
    qint64 download = 0;
    qint64 unpacked = 0;
    QStringList unity;
    QStringList backend;
    for (const Version &version : chosen) {
        download += version.zipSize;
        unpacked += version.unpackedSize;
        if (!unity.contains(version.unity)) unity.append(version.unity);
        if (!backend.contains(version.backend)) backend.append(version.backend);
    }
    const auto shortList = [](const QStringList &items) {
        return items.size() <= MaxListed ? items.join(", ") : tr("%1 and %n more", nullptr, int(items.size() - MaxListed)).arg(items.mid(0, MaxListed).join(", "));
    };
    ui->versionValue->setText(tr("%n version(s)", nullptr, int(chosen.size())));
    ui->releasedValue->setText(chosen.last().date == chosen.first().date ? chosen.first().date : tr("%1 to %2").arg(chosen.last().date, chosen.first().date));
    ui->unityValue->setText(shortList(unity));
    ui->backendValue->setText(backend.join(", "));
    ui->downloadValue->setText(QLocale().formattedDataSize(download));
    ui->installedValue->setText(QLocale().formattedDataSize(unpacked));
    ui->shaValue->setText(QString());
}

QList<Version> InstallDialog::parse(const QByteArray &data, const QString &list) {
    QList<Version> parsed;
    QJsonParseError err;
    auto document = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError) return parsed;

    const auto array = document.object().value(list).toArray();

    for (const auto& entry : array) {
        auto object = entry.toObject();
        QString version = object.value("version").toString();
        qint64 timestamp = object.value("timestamp").toVariant().toLongLong();
        QString date = QDateTime::fromSecsSinceEpoch(timestamp).toString("dd/MM/yyyy");
        QString unity = object.value("unityVersion").toString();
        QString backend;
        if (object.value("il2cpp").toBool()) backend = "IL2CPP";
        else backend = "Mono";
        qint64 zipSize = object.value("zipSize").toVariant().toLongLong();
        QString download = QLocale().formattedDataSize(zipSize);
        qint64 unpackedSize = object.value("unpackedSize").toVariant().toLongLong();
        QString installed = QLocale().formattedDataSize(unpackedSize);
        QString sha256 = object.value("sha256").toString();
        QString id = object.value("id").toString();

        QStringList urls;
        for (const auto& u : object.value("urls").toArray())
            urls.append(u.toString());

        parsed.append({version, date, unity, backend, download, installed,
                       sha256.left(7), urls, sha256, zipSize, id, unpackedSize, timestamp, object.value("regama").toString()});
    }
    return parsed;
}

QList<Version> InstallDialog::regama(const QByteArray &data) {
    const QList<Version> listed = parse(data, "regama");
    QFile bundled(":/versions.json");
    return listed.isEmpty() && bundled.open(QIODevice::ReadOnly) ? parse(bundled.readAll(), "regama") : listed;
}

int InstallDialog::yearOf(const Version &version) {
    if (version.timestamp <= 0) return 0;
    return QDateTime::fromSecsSinceEpoch(version.timestamp, QTimeZone::UTC).date().year();
}

std::optional<Version> InstallDialog::bestForDate(const QList<Version> &versions, const QString &isoDate) {
    const QString trimmed = isoDate.trimmed();
    if (trimmed.isEmpty()) return std::nullopt;

    QDateTime dt = QDateTime::fromString(trimmed, Qt::ISODate);
    int targetYear = 0;
    qint64 targetSecs = 0;
    if (dt.isValid()) {
        dt = dt.toUTC();
        targetYear = dt.date().year();
        targetSecs = dt.toSecsSinceEpoch();
    } else {
        bool ok = false;
        const int y = trimmed.left(4).toInt(&ok);
        if (!ok || y < 2011 || y > 2100) return std::nullopt;
        targetYear = y;
        targetSecs = QDateTime(QDate(y, 7, 1), QTime(0, 0), QTimeZone::UTC).toSecsSinceEpoch();
    }

    std::optional<Version> sameYearBest;
    std::optional<Version> closest;
    qint64 closestDiff = std::numeric_limits<qint64>::max();

    for (const Version &v : versions) {
        if (v.version.isEmpty() || v.urls.isEmpty() || v.timestamp <= 0) continue;
        const int y = yearOf(v);
        if (y == targetYear) {
            if (!sameYearBest || v.timestamp > sameYearBest->timestamp)
                sameYearBest = v;
        }
        const qint64 diff = qAbs(v.timestamp - targetSecs);
        if (!closest || diff < closestDiff) {
            closest = v;
            closestDiff = diff;
        }
    }
    return sameYearBest ? sameYearBest : closest;
}

void InstallDialog::populate(const QList<Version> &listed) {
    model->removeRows(0, model->rowCount());
    versions = listed;
    for (const Version &version : std::as_const(versions))
        model->appendRow({new QStandardItem(version.title()), new QStandardItem(version.date)});
    ui->versionsTreeView->setCurrentIndex(proxy->index(0,0));
}

void InstallDialog::loadVersions() {
    model = new QStandardItemModel(this);
    model->setHorizontalHeaderLabels({tr("Version"), tr("Released")});

    proxy = new QSortFilterProxyModel(this);
    proxy->setSourceModel(model);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    proxy->setFilterKeyColumn(-1);

    ui->versionsTreeView->setModel(proxy);

    ui->versionsTreeView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(ui->versionsTreeView->selectionModel(), &QItemSelectionModel::currentChanged, this, &InstallDialog::onVersionSelected);
    connect(ui->versionsTreeView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &InstallDialog::showSelection);
    connect(ui->searchLineEdit, &QLineEdit::textChanged, proxy, &QSortFilterProxyModel::setFilterFixedString);

    ui->versionsTreeView->setCurrentIndex(QModelIndex());
    ui->versionsTreeView->clearSelection();
    ui->versionsTreeView->setRootIsDecorated(false);
    ui->versionsTreeView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->versionsTreeView->setAlternatingRowColors(true);
    ui->versionsTreeView->header()->setSectionResizeMode(QHeaderView::Stretch);
    ui->versionsTreeView->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
}
