#include "mainwindow.h"
#include "dialogs.h"
#include "account.h"
#include "archivepage.h"
#include "eventpage.h"
#include "ui_mainwindow.h"
#include "installdialog.h"
#include "installprogressdialog.h"
#include "launchdialog.h"
#include "assetinstaller.h"
#include "contentimporter.h"
#include "downloadmanager.h"
#include "settingsdialog.h"
#include "worldsdialog.h"
#include "serverspage.h"
#include "versionprompt.h"
#include "gamelauncher.h"
#include "discordpresence.h"
#include "links.h"
#include "settings.h"
#include "creditsdialog.h"
#include "serverdialog.h"
#include "sharebar.h"
#include "tunnel.h"
#include "paths.h"
#include "theme.h"
#include "updater.h"
#include "webplayerruntime.h"
#include <QAction>
#include <QApplication>
#include <QResizeEvent>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QStackedWidget>
#include <QTabBar>
#include <QFileIconProvider>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmap>
#include <QStyleHints>
#include <QIcon>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSslError>
#include <QMessageBox>
#include <QMenu>
#include <QShortcut>
#include <QDirIterator>
#include <QProgressDialog>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QInputDialog>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QStyle>
#include <QPushButton>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QVersionNumber>
#include <QProgressDialog>
#include <algorithm>
#include <memory>
#include <optional>

static constexpr int NameRole = Qt::UserRole + 1;
static constexpr int VersionRole = Qt::UserRole + 2;
static constexpr int UnityRole = Qt::UserRole + 3;

static QString clientVersion(const QStandardItem *item) {
    if (!item) return {};
    const QString version = item->data(VersionRole).toString();
    return version.isEmpty() && item->data(UnityRole).toString().startsWith("3.4") ? "2012" : version;
}

static QString versionTitle(const QString &name, const QString &version) {
    if (version.isEmpty()) return name;
    return name == version ? QCoreApplication::translate("MainWindow", "KoGaMa %1").arg(version)
                           : QCoreApplication::translate("MainWindow", "%1 (KoGaMa %2)").arg(name, version);
}

static QIcon unknownIcon() {
    return Theme::icon(":/unknown.png");
}

static void openSite(const QString &page) {
    QUrl url("https://openkogama.org/" + page);
    const QString language = Settings::language();
    if (!language.isEmpty()) url.setQuery(QUrlQuery({{"lang", language}}));
    QDesktopServices::openUrl(url);
}

static QIcon instanceIcon(const QDir &dir, const QFileIconProvider &provider) {
    const QString cached = dir.filePath("icon.png");
    if (QFile::exists(cached)) return QIcon(cached);
    const QString exe = dir.entryList({"*.exe"}, QDir::Files).value(0);
    if (exe.isEmpty()) return unknownIcon();
    const QPixmap pixmap = provider.icon(QFileInfo(dir.filePath(exe))).pixmap(64);
    if (pixmap.isNull()) return unknownIcon();
    pixmap.save(cached);
    return QIcon(pixmap);
}

static bool saveInstanceName(const QString &path, const QString &name) {
    QFile file(QDir(path).filePath("instance.json"));
    QJsonObject meta;
    if (file.open(QIODevice::ReadOnly)) {
        meta = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
    }

    meta["name"] = name;
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    file.write(QJsonDocument(meta).toJson());
    return true;
}

static bool copyInstance(const QString &source, const QString &dest) {
    QDir from(source);
    QDir to(dest);
    if (!to.mkpath(".")) return false;

    QDirIterator it(source, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFileInfo entry(it.next());
        QString target = to.filePath(from.relativeFilePath(entry.filePath()));
        if (entry.isDir()) {
            if (!to.mkpath(target)) return false;
        } else if (!QFile::copy(entry.filePath(), target)) {
            return false;
        }
    }
    return true;
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    m_downloads = new DownloadManager(this);
    m_downloadsPopup = new DownloadsPopup(m_downloads, this);
    m_downloadsButton = new QPushButton(ui->headerBar);
    m_downloadsButton->setObjectName("downloadsButton");
    ui->versionCombo->setMinimumWidth(180);
    ui->headerBar->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    ui->headerLayout->addWidget(m_downloadsButton);
    connect(m_downloadsButton, &QPushButton::clicked, this, [this]() {
        if (m_downloadsPopup->isVisible()) m_downloadsPopup->hide();
        else m_downloadsPopup->showBelow(m_downloadsButton);
    });
    connect(m_downloads, &DownloadManager::changed, this, &MainWindow::updateDownloadsButton);
    connect(m_downloads, &DownloadManager::jobCompleted, this, [this](const QString &kind, int id, const QUrl &thumbnailUrl) {
        if (kind == "map" && thumbnailUrl.isValid() && m_worlds)
            m_worlds->setArchiveThumbnail(id, thumbnailUrl);
    });
    connect(m_downloads, &DownloadManager::batchSettled, this, [this](const QString &kind, int lastId) {
        if (m_worlds) m_worlds->refreshAfterImport(kind, lastId);
    });
    connect(m_downloadsPopup, &DownloadsPopup::showRequested, this, [this](const QString &kind, int id) {
        if (!m_worlds) return;
        if (kind == "map") {
            ui->mainTabs->setCurrentWidget(ui->playTab);
            ui->playStack->setCurrentWidget(ui->worldsPage);
            m_worlds->showWorlds(id);
        } else if (kind == "avatar") {
            ui->mainTabs->setCurrentWidget(ui->avatarsTab);
            m_worlds->showAvatars(id);
        } else {
            ui->mainTabs->setCurrentWidget(ui->inventoryTab);
            m_worlds->showInventory(id);
        }
    });
    updateDownloadsButton();
    ui->menuBar->setNativeMenuBar(false);
    ui->menuBar->setCornerWidget(ui->headerBar, Qt::TopRightCorner);
    ui->headerBar->installEventFilter(this);
    m_servers = new ServersPage(this);
    ui->mainTabs->insertTab(1, m_servers, QString());
    m_archive = new ArchivePage(this);
    ui->mainTabs->insertTab(ui->mainTabs->indexOf(ui->inventoryTab) + 1, m_archive, QString());
    m_avatarsPrompt = new VersionPrompt(VersionPrompt::Avatars, ui->avatarsTab);
    ui->avatarsLayout->addWidget(m_avatarsPrompt);
    m_inventoryPrompt = new VersionPrompt(VersionPrompt::Inventory, ui->inventoryTab);
    ui->inventoryLayout->addWidget(m_inventoryPrompt);
    ui->mainTabs->removeTab(ui->mainTabs->indexOf(ui->versionsTab));
    m_versionsWindow = new QDialog(this);
    m_versionsWindow->resize(720, 480);
    auto *versionsLayout = new QVBoxLayout(m_versionsWindow);
    versionsLayout->setContentsMargins(12, 4, 12, 12);
    versionsLayout->addWidget(ui->versionsTab);
    ui->versionsTab->show();
    m_event = new EventPage(this);
    ui->mainTabs->insertTab(1, m_event, QString());
    ui->mainTabs->setTabVisible(1, false);
    connect(m_event, &EventPage::availableChanged, this, [this](bool available) {
        ui->mainTabs->setTabVisible(ui->mainTabs->indexOf(m_event), available);
    });
    connect(m_archive, &ArchivePage::importRequested, this, [this](const ImportRequest &request, const QUrl &thumbnailUrl) {
        openImport(request, false, thumbnailUrl);
    });
    connect(m_archive, &ArchivePage::clientForYearRequested, this, [this](const QString &published, const QString &mapName) {
        offerMapClient(published, mapName, true);
    });
    connect(m_servers, &ServersPage::joinRequested, this, &MainWindow::joinServer);
    m_share = new ShareBar(this);
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->mainTabs), m_share);
    Theme::decorate(ui->mainTabs->tabBar(), {"gamepad", "star", "globe", "user", "cubes", "floppy"}, true);
    m_tabStrip = new QFrame(ui->centralwidget);
    m_tabStrip->setObjectName("tabStrip");
    m_tabStrip->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_tabStrip->lower();
    fitStyle();
    ui->centralwidget->installEventFilter(this);
    ui->mainTabs->installEventFilter(this);
    connect(m_share, &ShareBar::listed, this, [this](const QString &address, const QString &title) {
        if (!m_hostClient || m_hostClient->property("listed").toString() == address) return;
        m_hostClient->setProperty("listed", address);
        DiscordPresence::join(m_hostClient, address, title);
        m_servers->reportPlaying(m_hostClient, address);
    });
    m_guide = new QAction(this);
    connect(m_guide, &QAction::triggered, this, []() {
        QDesktopServices::openUrl(QUrl("https://github.com/openkogama/openkogama-server/blob/main/HOSTING.md"));
    });
    ui->menuHelp->insertAction(ui->actionCredits, m_guide);
    m_updates = new QAction(this);
    connect(m_updates, &QAction::triggered, this, [this]() { Updater::check(this, m_updates, true); });
    ui->menuHelp->insertAction(ui->actionCredits, m_updates);
    m_terms = new QAction(this);
    connect(m_terms, &QAction::triggered, this, []() { openSite("terms/"); });
    ui->menuHelp->insertAction(ui->actionCredits, m_terms);
    m_privacy = new QAction(this);
    connect(m_privacy, &QAction::triggered, this, []() { openSite("privacy/"); });
    ui->menuHelp->insertAction(ui->actionCredits, m_privacy);
    ui->menuHelp->addSeparator();
    m_about = ui->menuHelp->addAction(QString());
    m_about->setEnabled(false);
    m_serverSettings = new QAction(this);
    connect(m_serverSettings, &QAction::triggered, this, &MainWindow::editServerSettings);
    ui->menuFile->addAction(m_serverSettings);
    m_versions = new QAction(this);
    connect(m_versions, &QAction::triggered, this, [this]() {
        m_versionsWindow->show();
        m_versionsWindow->raise();
        m_versionsWindow->activateWindow();
    });
    ui->menuFile->insertAction(ui->actionLaunch, m_versions);
    retranslate();
    Theme::decorate(ui->actionLaunch, "play");
    Theme::decorate(ui->actionInstall, "plus");
    Theme::decorate(ui->actionSettings, "cog");
    Theme::decorate(m_serverSettings, "server");
    Theme::decorate(m_versions, "tags");
    Theme::decorate(ui->actionDiscord, ":/discord.png");
    Theme::decorate(m_guide, "book");
    Theme::decorate(m_updates, "refresh");
    Theme::decorate(m_terms, "file");
    Theme::decorate(m_privacy, "lock");
    Theme::decorate(ui->actionCredits, "heart");
    connect(m_share, &ShareBar::settingsRequested, this, &MainWindow::editServerSettings);
    m_net = new QNetworkAccessManager(this);
    for (VersionPrompt *prompt : {m_avatarsPrompt, m_inventoryPrompt}) {
        connect(prompt, &VersionPrompt::addRequested, this, &MainWindow::onInstallTriggered);
        connect(prompt, &VersionPrompt::openRequested, this, [this]() {
            const QString path = ui->versionCombo->currentData().toString();
            if (!path.isEmpty()) launchInstance(path);
        });
    }
    connect(ui->actionInstall, &QAction::triggered, this, &MainWindow::onInstallTriggered);
    connect(ui->actionDiscord, &QAction::triggered, this, &MainWindow::onDiscordTriggered);
    connect(ui->actionCredits, &QAction::triggered, this, [this]() { CreditsDialog(this).exec(); });
    connect(ui->actionLaunch, &QAction::triggered, this, &MainWindow::onLaunchTriggered);
    connect(ui->actionSettings, &QAction::triggered, this, [this]() { SettingsDialog(this).exec(); });
    connect(ui->addVersionButton, &QToolButton::clicked, this, &MainWindow::onInstallTriggered);
    auto *versionMenu = new QMenu(this);
    versionMenu->addAction(ui->actionRenameVersion);
    versionMenu->addAction(ui->actionDuplicateVersion);
    versionMenu->addAction(ui->actionShowVersionFolder);
    versionMenu->addSeparator();
    versionMenu->addAction(ui->actionDeleteVersion);
    ui->moreVersionButton->setMenu(versionMenu);
    connect(ui->firstVersionButton, &QPushButton::clicked, this, &MainWindow::onInstallTriggered);
    connect(ui->noVersionsButton, &QPushButton::clicked, this, &MainWindow::onInstallTriggered);
    connect(ui->openWorldsButton, &QPushButton::clicked, this, &MainWindow::onLaunchTriggered);
    connect(ui->useVersionButton, &QPushButton::clicked, this, [this]() { openVersion(ui->instancesView->currentIndex()); });
    connect(ui->actionRenameVersion, &QAction::triggered, this, &MainWindow::renameInstance);
    connect(ui->actionDuplicateVersion, &QAction::triggered, this, &MainWindow::duplicateInstance);
    connect(ui->actionShowVersionFolder, &QAction::triggered, this, &MainWindow::showInstanceFolder);
    connect(ui->actionDeleteVersion, &QAction::triggered, this, &MainWindow::deleteInstance);

    instances = new QStandardItemModel(this);
    ui->instancesView->setModel(instances);
    ui->instancesView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->instancesView->setIconSize(QSize(32, 32));
    ui->instancesView->setSpacing(0);
    ui->instancesView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->instancesView, &QListView::customContextMenuRequested, this, &MainWindow::showInstanceMenu);
    connect(ui->instancesView->selectionModel(), &QItemSelectionModel::currentChanged, this, [this]() { updateInstanceActions(); });
    connect(instances, &QStandardItemModel::itemChanged, this, &MainWindow::onInstanceRenamed);
    auto *renameShortcut = new QShortcut(QKeySequence(Qt::Key_F2), ui->instancesView);
    renameShortcut->setContext(Qt::WidgetShortcut);
    connect(renameShortcut, &QShortcut::activated, this, &MainWindow::renameInstance);
    auto *deleteShortcut = new QShortcut(QKeySequence::Delete, ui->instancesView);
    deleteShortcut->setContext(Qt::WidgetShortcut);
    connect(deleteShortcut, &QShortcut::activated, this, &MainWindow::deleteInstance);
    connect(ui->instancesView, &QListView::activated, this, &MainWindow::openVersion);
    connect(ui->versionSearchLineEdit, &QLineEdit::textChanged, this, [this]() { filterInstances(); });
    connect(ui->versionCombo, &QComboBox::currentIndexChanged, this, [this]() { onVersionChanged(); });
    connect(ui->mainTabs, &QTabWidget::currentChanged, this, [this]() {
        showAvatarsOrInventory();
        if (ui->mainTabs->currentWidget() == m_archive)
            m_archive->load();
        updateInstanceActions();
    });

    QFile catalog(":/versions.json");
    if (catalog.open(QIODevice::ReadOnly))
        m_versionsJson = catalog.readAll();
    loadInstances();
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [this]() { loadInstances(); });
    fetchVersions();
    m_event->load();
    if (ui->versionCombo->currentIndex() >= 0)
        QTimer::singleShot(0, this, [this]() {
            if (m_autoLaunch) onLaunchTriggered();
        });
}

void MainWindow::retranslate() {
    setWindowTitle(tr("OpenKogama"));
    ui->versionCombo->setPlaceholderText(tr("No versions installed"));
    const QComboBox::SizeAdjustPolicy policy = ui->versionCombo->sizeAdjustPolicy();
    ui->versionCombo->setSizeAdjustPolicy(policy == QComboBox::AdjustToContents ? QComboBox::AdjustToContentsOnFirstShow : QComboBox::AdjustToContents);
    ui->versionCombo->setSizeAdjustPolicy(policy);
    m_downloadsButton->setAccessibleName(tr("Downloads"));
    m_downloadsButton->setToolTip(tr("Show ongoing and recent downloads"));
    ui->mainTabs->setTabText(ui->mainTabs->indexOf(m_servers), tr("&Servers"));
    ui->mainTabs->setTabText(ui->mainTabs->indexOf(m_archive), tr("&Archive"));
    ui->mainTabs->setTabText(ui->mainTabs->indexOf(m_event), tr("&Event"));
    m_guide->setText(tr("Host a server that stays online..."));
    m_updates->setText(tr("Check for updates..."));
    m_terms->setText(tr("Terms of Use"));
    m_privacy->setText(tr("Privacy Policy"));
    const QString version = Updater::version();
    m_about->setText(tr("OpenKogama %1").arg(version.isEmpty() ? QStringLiteral("dev") : version));
    m_serverSettings->setText(tr("Server and plugins..."));
    m_versions->setText(tr("Versions..."));
    m_versionsWindow->setWindowTitle(tr("Versions"));
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) return;
    ui->retranslateUi(this);
    retranslate();
    loadInstances();
}

void MainWindow::fetchVersions(std::function<void()> done) {
    auto *nam = new QNetworkAccessManager(this);
    QNetworkReply *reply = nam->get(QNetworkRequest(QUrl("https://cdn.openkogama.org/versions.json")));
    auto sslErrors = std::make_shared<QStringList>();
    connect(reply, &QNetworkReply::sslErrors, this, [sslErrors](const QList<QSslError> &errors) {
        for (const QSslError &error : errors)
            sslErrors->append(error.errorString());
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, nam, sslErrors, done]() {
        reply->deleteLater();
        nam->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            m_versionsJson = reply->readAll();
            m_versionsError.clear();
        } else {
            m_versionsError = reply->errorString();
            if (!sslErrors->isEmpty())
                m_versionsError += "" + sslErrors->join("");
        }
        if (done) done();
    });
}

void MainWindow::loadInstances(const QString &selectPath) {
    QString wanted = selectPath;
    if (wanted.isEmpty()) wanted = ui->versionCombo->currentData().toString();
    if (wanted.isEmpty()) wanted = Settings::lastInstance();
    QSignalBlocker comboBlocker(ui->versionCombo);
    instances->clear();
    ui->versionCombo->clear();
    QDir dir(Paths::instances());
    QFileIconProvider iconProvider;
    QList<QPair<QString, QJsonObject>> found;
    for (const QString &folder : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile file(dir.filePath(folder) + "/instance.json");
        if (file.open(QIODevice::ReadOnly))
            found.append({folder, QJsonDocument::fromJson(file.readAll()).object()});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) {
        return QVersionNumber::fromString(a.second.value("version").toString()) < QVersionNumber::fromString(b.second.value("version").toString());
    });
    for (const auto &[folder, meta] : std::as_const(found)) {
        QDir instanceDir(dir.filePath(folder));
        QString version = meta.value("version").toString();
        QString name = meta.value("name").toString();
        if (name.isEmpty()) name = version.isEmpty() ? folder : version;

        const QIcon icon = instanceIcon(instanceDir, iconProvider);
        auto *item = new QStandardItem(icon, name);
        item->setToolTip(tr("KoGaMa %1").arg(version));
        item->setData(instanceDir.path(), Qt::UserRole);
        item->setData(name, NameRole);
        item->setData(version, VersionRole);
        item->setData(meta.value("unityVersion").toString(), UnityRole);
        instances->appendRow(item);
        ui->versionCombo->addItem(icon, versionTitle(name, version), instanceDir.path());
    }
    int selected = ui->versionCombo->findData(wanted);
    if (selected < 0 && ui->versionCombo->count() > 0) selected = 0;
    ui->versionCombo->setCurrentIndex(selected);
    if (selected >= 0) {
        ui->instancesView->setCurrentIndex(instances->index(selected, 0));
        Settings::setLastInstance(ui->versionCombo->currentData().toString());
    }
    ui->versionCombo->setEnabled(selected >= 0);
    ui->noVersionsPage->setVisible(selected < 0);
    ui->versionSearchLineEdit->setVisible(selected >= 0);
    ui->instancesView->setVisible(selected >= 0);
    ui->selectedVersionGroup->setVisible(selected >= 0);
    filterInstances();
    updatePlayPage();
}

void MainWindow::filterInstances() {
    const QString search = ui->versionSearchLineEdit->text().trimmed();
    int first = -1;
    int visible = 0;
    for (int row = 0; row < instances->rowCount(); ++row) {
        const QModelIndex index = instances->index(row, 0);
        bool matches = index.data(NameRole).toString().contains(search, Qt::CaseInsensitive)
            || index.data(VersionRole).toString().contains(search, Qt::CaseInsensitive);
        ui->instancesView->setRowHidden(row, !matches);
        if (matches) {
            ++visible;
            if (first < 0) first = row;
        }
    }
    const QModelIndex current = ui->instancesView->currentIndex();
    if (!current.isValid() || ui->instancesView->isRowHidden(current.row()))
        ui->instancesView->setCurrentIndex(first >= 0 ? instances->index(first, 0) : QModelIndex());
    int total = instances->rowCount();
    ui->versionSearchLineEdit->setPlaceholderText(total > 0 ? tr("Search %n version(s)...", nullptr, total) : tr("Search your versions..."));
    ui->versionStatusLabel->setText(total > 0 && visible == 0 ? tr("No versions match your search.") : QString());
    ui->versionStatusLabel->setVisible(!ui->versionStatusLabel->text().isEmpty());
    updateInstanceActions();
}

void MainWindow::updateInstanceActions() {
    const QModelIndex index = ui->instancesView->currentIndex();
    bool selected = index.isValid();
    ui->useVersionButton->setEnabled(selected);
    ui->moreVersionButton->setEnabled(selected);
    ui->actionRenameVersion->setEnabled(selected);
    ui->actionDuplicateVersion->setEnabled(selected);
    ui->actionShowVersionFolder->setEnabled(selected);
    bool active = selected && ((m_worlds && index.data(Qt::UserRole).toString() == m_activePath)
        || std::any_of(m_remoteClients.cbegin(), m_remoteClients.cend(), [&](const QPointer<QProcess> &client) {
            return client && client->state() != QProcess::NotRunning
                && client->property("instancePath").toString() == index.data(Qt::UserRole).toString();
        }));
    ui->actionDeleteVersion->setEnabled(selected && !active);
    ui->actionDeleteVersion->setText(active ? tr("Delete... (switch to another version first)") : tr("Delete..."));
    const QString version = index.data(VersionRole).toString();
    ui->instanceNameLabel->setText(selected ? index.data(NameRole).toString() : tr("No version selected"));
    const QString unity = index.data(UnityRole).toString();
    ui->instanceVersionLabel->setText(selected && !unity.isEmpty() ? tr("Unity %1").arg(unity) : QString());
    ui->actionLaunch->setEnabled(ui->versionCombo->currentIndex() >= 0);
}

void MainWindow::updatePlayPage() {
    bool installed = ui->versionCombo->currentIndex() >= 0;
    ui->welcomeTitle->setText(installed ? tr("Ready to play?") : tr("Let's get started"));
    ui->welcomeDescription->setText(installed ? tr("Open your worlds to play, build or create something new.") : tr("Add a game version, then choose a world to play or build."));
    ui->openWorldsButton->setVisible(installed);
    ui->firstVersionButton->setVisible(!installed);
    m_avatarsPrompt->setInstalled(installed);
    m_inventoryPrompt->setInstalled(installed);
    m_servers->setCanJoin(true);
}

void MainWindow::showAvatarsOrInventory() {
    if (!m_worlds) return;
    if (ui->mainTabs->currentWidget() == ui->avatarsTab) m_worlds->showAvatars();
    else if (ui->mainTabs->currentWidget() == ui->inventoryTab) m_worlds->showInventory();
}

void MainWindow::openVersion(const QModelIndex &index) {
    const QString path = index.data(Qt::UserRole).toString();
    if (path.isEmpty() || !launchInstance(path)) return;
    m_versionsWindow->hide();
    ui->mainTabs->setCurrentWidget(ui->playTab);
}

void MainWindow::onVersionChanged() {
    const QString path = ui->versionCombo->currentData().toString();
    if (path.isEmpty()) return;
    if (hasRemoteGames() && path != Settings::lastInstance()) {
        Dialogs::information(this, tr("Change version"), tr("Close the game before changing its version."));
        QSignalBlocker blocker(ui->versionCombo);
        ui->versionCombo->setCurrentIndex(ui->versionCombo->findData(Settings::lastInstance()));
        return;
    }
    if (m_worlds && path != m_activePath && !launchInstance(path)) {
        QSignalBlocker blocker(ui->versionCombo);
        ui->versionCombo->setCurrentIndex(ui->versionCombo->findData(m_activePath));
        return;
    }
    Settings::setLastInstance(path);
    updatePlayPage();
    updateHostVersion();
}

MainWindow::~MainWindow()
{
    if (m_worlds) m_worlds->reject();
    delete ui;
}

void MainWindow::onInstallTriggered() {
    if (m_installing) return;
    m_installing = true;
    ui->actionInstall->setEnabled(false);
    ui->addVersionButton->setEnabled(false);
    ui->firstVersionButton->setEnabled(false);
    ui->noVersionsButton->setEnabled(false);
    if (m_versionsJson.isEmpty()) {
        fetchVersions([this]() {
            m_installing = false;
            ui->actionInstall->setEnabled(true);
            ui->addVersionButton->setEnabled(true);
            ui->firstVersionButton->setEnabled(true);
            ui->noVersionsButton->setEnabled(true);
            if (m_versionsJson.isEmpty())
                Dialogs::warning(this, tr("Add version"), tr("Could not load the version list. Check your internet connection and try again.\n%1").arg(m_versionsError));
            else
                onInstallTriggered();
        });
        return;
    }
    InstallDialog dialog(m_versionsJson, this);
    if (dialog.exec() == QDialog::Accepted) {
        const QList<Version> chosen = dialog.selectedVersions();
        QString installed;
        for (const Version &version : chosen) {
            InstallProgressDialog progress(version, chosen.size() == 1 ? dialog.instanceName() : version.version, this);
            if (progress.exec() != QDialog::Accepted) break;
            installed = progress.installedPath();
        }
        if (!installed.isEmpty()) {
            loadInstances(installed);
            m_versionsWindow->hide();
            ui->mainTabs->setCurrentWidget(ui->playTab);
            onLaunchTriggered();
        }
    }
    m_installing = false;
    ui->actionInstall->setEnabled(true);
    ui->addVersionButton->setEnabled(true);
    ui->firstVersionButton->setEnabled(true);
    ui->noVersionsButton->setEnabled(true);
}

void MainWindow::onDiscordTriggered() {
    QDesktopServices::openUrl(QUrl("https://discord.gg/u6tKuP3k4M"));
}

void MainWindow::onLaunchTriggered() {
    const QString path = ui->versionCombo->currentData().toString();
    if (path.isEmpty()) return;
    if (launchInstance(path)) {
        ui->mainTabs->setCurrentWidget(ui->playTab);
    } else if (m_worlds) {
        QSignalBlocker blocker(ui->versionCombo);
        ui->versionCombo->setCurrentIndex(ui->versionCombo->findData(m_activePath));
    }
}

void MainWindow::showInstanceMenu(const QPoint &pos) {
    QModelIndex index = ui->instancesView->indexAt(pos);

    if (!index.isValid()) {
        ui->instancesView->setCurrentIndex({});
        QMenu menu(this);
        menu.addAction(ui->actionInstall);
        menu.exec(ui->instancesView->viewport()->mapToGlobal(pos));
        return;
    }
    ui->instancesView->setCurrentIndex(index);

    QMenu menu(this);
    QAction *launch = menu.addAction(tr("Open worlds"));
    menu.addSeparator();
    QAction *rename = menu.addAction(tr("Rename"));
    QAction *duplicate = menu.addAction(tr("Duplicate"));
    QAction *folder = menu.addAction(tr("Show in Explorer"));
    QAction *remove = menu.addAction(tr("Delete"));

    QAction *chosen = menu.exec(ui->instancesView->viewport()->mapToGlobal(pos));
    if (chosen == launch)
        launchInstance(index.data(Qt::UserRole).toString());
    else if (chosen == rename)
        renameInstance();
    else if (chosen == duplicate)
        duplicateInstance();
    else if (chosen == folder)
        showInstanceFolder();
    else if (chosen == remove)
        deleteInstance();
}

void MainWindow::renameInstance() {
    QModelIndex index = ui->instancesView->currentIndex();
    if (!index.isValid()) return;
    ui->instancesView->edit(index);
}

void MainWindow::onInstanceRenamed(QStandardItem *item) {
    QString name = item->text().trimmed();
    QString previous = item->data(NameRole).toString();
    if (name == previous) return;
    if (name.isEmpty()) {
        item->setText(previous);
        return;
    }

    if (!saveInstanceName(item->data(Qt::UserRole).toString(), name)) {
        Dialogs::warning(this, tr("Rename"), tr("Could not save instance.json"));
        item->setText(previous);
        return;
    }
    item->setData(name, NameRole);
    int row = ui->versionCombo->findData(item->data(Qt::UserRole));
    if (row >= 0) {
        QSignalBlocker blocker(ui->versionCombo);
        const QString version = item->data(VersionRole).toString();
        ui->versionCombo->setItemText(row, versionTitle(name, version));
    }
    updateInstanceActions();
}

void MainWindow::showInstanceFolder() {
    QModelIndex index = ui->instancesView->currentIndex();
    if (!index.isValid()) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(index.data(Qt::UserRole).toString()));
}

void MainWindow::duplicateInstance() {
    QModelIndex index = ui->instancesView->currentIndex();
    if (!index.isValid()) return;

    QString source = index.data(Qt::UserRole).toString();
    QString name = tr("%1 (copy)").arg(index.data(NameRole).toString());
    QString folder = QFileInfo(source).fileName() + " (copy)";
    QString dest = Paths::instances() + "/" + folder;
    for (int n = 2; QDir(dest).exists(); n++)
        dest = Paths::instances() + "/" + folder + " (" + QString::number(n) + ")";

    auto *progress = new QProgressDialog(tr("Duplicating %1...").arg(index.data(NameRole).toString()), QString(), 0, 0, this);
    progress->setWindowTitle(tr("Duplicate version"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->show();

    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, progress, dest, name]() {
        progress->deleteLater();
        watcher->deleteLater();
        if (!watcher->result() || !saveInstanceName(dest, name)) {
            QDir(dest).removeRecursively();
            Dialogs::warning(this, tr("Duplicate version"), tr("Could not copy the version files"));
            return;
        }
        loadInstances();
        const auto copied = instances->match(instances->index(0, 0), Qt::UserRole, dest, 1, Qt::MatchExactly);
        if (!copied.isEmpty()) ui->instancesView->setCurrentIndex(copied.first());
    });
    watcher->setFuture(QtConcurrent::run([source, dest]() { return copyInstance(source, dest); }));
}

void MainWindow::deleteInstance() {
    QModelIndex index = ui->instancesView->currentIndex();
    if (!index.isValid()) return;

    if ((m_worlds && index.data(Qt::UserRole).toString() == m_activePath)
        || std::any_of(m_remoteClients.cbegin(), m_remoteClients.cend(), [&](const QPointer<QProcess> &client) {
            return client && client->state() != QProcess::NotRunning
                && client->property("instancePath").toString() == index.data(Qt::UserRole).toString();
        })) {
        Dialogs::information(this, tr("Delete version"), tr("Switch to another game version before deleting this one's files."));
        return;
    }
    auto answer = Dialogs::question(this, tr("Delete version"),
                                        tr("Delete \"%1\" and all its files? This can't be undone.").arg(index.data().toString()),
                                        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;

    QDir dir(index.data(Qt::UserRole).toString());
    if (QDir::cleanPath(dir.absolutePath()).startsWith(QDir::cleanPath(Paths::instances()) + "/") && !dir.removeRecursively())
        Dialogs::warning(this, tr("Delete version"), tr("Some files could not be deleted. Close the game if it is running and try again."));

    loadInstances();
}

bool MainWindow::prepareInstance(const QString &path, QString *executable) {
    QDir dir(path);
    QString exe = dir.entryList({"*.unityweb", "*.unity3d"}, QDir::Files).value(0);

    if (!exe.isEmpty()) {
        if (!QFile::exists(Paths::player())) {
            Dialogs::warning(this, tr("Launch"), tr("OpenKogama Player is missing from %1").arg(QDir::toNativeSeparators(Paths::player())));
            return false;
        }
        if (!WebPlayerRuntime::ensureInstalled(this, dir.filePath(exe)))
            return false;
    } else {
        QString data = dir.entryList({"*_Data"}, QDir::Dirs).value(0);
        if (data.isEmpty()) {
            Dialogs::warning(this, tr("Launch"), tr("This version can't be launched yet"));
            return false;
        }

        exe = data.chopped(5) + ".exe";
        if (!dir.exists(exe)) {
            QString other = dir.entryList({"*.exe"}, QDir::Files).value(0);
            if (other.isEmpty() || !dir.rename(other, exe)) {
                Dialogs::warning(this, tr("Launch"), tr("No game executable in %1").arg(path));
                return false;
            }
        }
    }

    *executable = exe;
    return true;
}

bool MainWindow::launchInstance(const QString &path) {
    if (m_worlds && path == m_activePath) return true;
    if ((m_worlds && m_worlds->hasRunningGames()) || hasRemoteGames()) {
        Dialogs::information(this, tr("Change version"), tr("Close the game before changing its version."));
        return false;
    }
    QString exe;
    if (!prepareInstance(path, &exe)) return false;
    const QString version = AssetInstaller::versionOf(path);
    QProcess *server = nullptr;
    if ((!m_localReady || !m_checkedVersions.contains(version)) && !startLocalServer(version, &server))
        return false;

    if (!m_worlds) {
        m_worlds = new WorldsDialog(path, exe, server, this);
        m_worlds->setWorldLauncher([this](int world, const QString &name, const QString &published, const QString &mode) {
            return launchWorldWithPicker(world, name, published, mode);
        });
        connect(m_worlds, &WorldsDialog::hostRequested, this, [this](int world, const QString &name, QProcess *client) {
            m_hostClient = client;
            const QString ver = !m_lastWorldVersion.isEmpty()
                ? m_lastWorldVersion
                : clientVersion(instances->item(ui->versionCombo->currentIndex()));
            m_share->share(world, name, ver);
        });
        connect(m_share, &ShareBar::hostedWorldChanged, m_worlds, &WorldsDialog::setHostedWorld);
        m_worlds->setHostedWorld(m_share->hostedWorld());
        m_worlds->setWindowFlags(Qt::Widget);
        m_worlds->hide();
        ui->worldsLayout->addWidget(m_worlds->worldsPage());
        ui->avatarsLayout->addWidget(m_worlds->avatarsPage());
        ui->inventoryLayout->addWidget(m_worlds->inventoryPage());
        m_worlds->worldsPage()->show();
        m_worlds->avatarsPage()->show();
        m_worlds->inventoryPage()->show();
        m_avatarsPrompt->hide();
        m_inventoryPrompt->hide();
        showAvatarsOrInventory();
    } else {
        m_worlds->setInstance(path, exe, server);
    }
    m_activePath = path;
    Settings::setLastInstance(path);
    {
        QSignalBlocker blocker(ui->versionCombo);
        ui->versionCombo->setCurrentIndex(ui->versionCombo->findData(path));
    }
    ui->playStack->setCurrentWidget(ui->worldsPage);
    updateInstanceActions();
    updatePlayPage();
    updateHostVersion();
    return true;
}

bool MainWindow::startLocalServer(const QString &version, QProcess **server) {
    LaunchDialog launch(version, this);
    if (launch.exec() != QDialog::Accepted) return false;
    *server = launch.server();
    m_checkedVersions.insert(version);
    m_localReady = true;
    return true;
}

bool MainWindow::hasRemoteGames() const {
    return std::any_of(m_remoteClients.cbegin(), m_remoteClients.cend(), [](const QPointer<QProcess> &client) {
        return client && client->state() != QProcess::NotRunning;
    });
}

void MainWindow::joinServer(const QString &address) {
    if (Settings::nickname().isEmpty()) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Join"), tr("Pick a nickname that other players will see:"), QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        Settings::setNickname(name.left(20));
    }
    if (Tunnel::isAddress(address)) {
        joinCode(address);
        return;
    }
    const GameServer server{QString(), address, QString(), {}, m_servers->clientsOf(address)};
    const int current = ui->versionCombo->currentIndex();
    if (current < 0 || !server.accepts(clientVersion(instances->item(current)))) {
        int match = -1;
        for (int row = instances->rowCount() - 1; row >= 0 && match < 0; --row)
            if (server.accepts(clientVersion(instances->item(row)))) match = row;
        if (match < 0) {
            offerVersion(server.clients, m_servers->titleOf(address), [this, address]() { joinServer(address); });
            return;
        }
        ui->versionCombo->setCurrentIndex(match);
    }
    const QString path = ui->versionCombo->currentData().toString();
    if (path.isEmpty()) return;
    QString exe;
    if (!prepareInstance(path, &exe)) return;
    QProcess *client = GameLauncher::start(path, exe, address, "play", 0, this, this, {}, [this, address]() { joinServer(address); });
    if (!client) return;
    if (m_servers->isPublic(address)) {
        DiscordPresence::join(client, address, m_servers->titleOf(address));
        m_servers->reportPlaying(client, address);
    }
    client->setProperty("instancePath", path);
    m_remoteClients.append(client);
    connect(client, &QProcess::finished, this, [this, client]() {
        m_remoteClients.removeAll(client);
        updateInstanceActions();
    });
    Settings::setLastInstance(path);
    updateInstanceActions();
}

void MainWindow::offerVersion(const QStringList &clients, const QString &title, std::function<void()> then) {
    if (m_installing) return;
    const GameServer wanted{QString(), QString(), QString(), {}, clients};
    std::optional<Version> best;
    for (const Version &version : InstallDialog::parse(m_versionsJson))
        if (wanted.accepts(version.version)
            && (!best || QVersionNumber::fromString(version.version) > QVersionNumber::fromString(best->version)))
            best = version;
    const QString server = title.isEmpty() ? tr("This server") : title.toHtmlEscaped();
    if (!best) {
        Dialogs::information(this, tr("Join"), tr("%1 plays KoGaMa %2. Add it on the Versions tab first.").arg(server, clients.join(", ").toHtmlEscaped()));
        return;
    }
    if (Dialogs::question(this, tr("Join"), tr("%1 plays KoGaMa %2, which you don't have yet. Download it now (%3)?")
            .arg(server, best->version, best->download)) != QMessageBox::Yes)
        return;
    m_installing = true;
    InstallProgressDialog progress(*best, best->version, this);
    const bool installed = progress.exec() == QDialog::Accepted;
    m_installing = false;
    if (!installed) return;
    loadInstances(progress.installedPath());
    then();
}

void MainWindow::skipStartupLaunch() {
    m_autoLaunch = false;
}

void MainWindow::openLink(const QString &link) {
    if (isMinimized()) showNormal();
    raise();
    activateWindow();
    if (const QString code = Links::signInCodeOf(link); !code.isEmpty()) {
        const Account::Reply reply = Account::finishSignIn(code);
        if (reply.ok() && !GameLauncher::resumeJoin())
            Dialogs::information(this, tr("Account"), tr("Signed in as %1.").arg(reply.body.value("name").toString()));
        else if (!reply.ok()) Dialogs::warning(this, tr("Account"), tr("Could not sign in. %1").arg(reply.error()));
        return;
    }
    if (const auto request = Links::importOf(link)) {
        openImport(*request);
        return;
    }
    const QString address = Links::serverOf(link);
    if (address.isEmpty()) return;
    ui->mainTabs->setCurrentWidget(m_servers);
    const QString title = m_servers->titleOf(address);
    const QString shown = !title.isEmpty() ? title
        : Tunnel::isAddress(address) ? Tunnel::display(Tunnel::code(address)) : QUrl(address).host();
    if (Dialogs::question(this, tr("Join"), tr("Join %1?").arg(shown.toHtmlEscaped())) != QMessageBox::Yes) return;
    joinServer(address);
}

void MainWindow::checkForUpdates() {
    Updater::check(this, m_updates, false);
}

void MainWindow::updateDownloadsButton() {
    const int active = m_downloads ? m_downloads->activeCount() : 0;
    m_downloadsButton->setText(active > 0 ? QString::number(active) : QString());
    m_downloadsButton->setProperty("active", active > 0);
    m_downloadsButton->style()->unpolish(m_downloadsButton);
    m_downloadsButton->style()->polish(m_downloadsButton);
}

bool MainWindow::offerMapClient(const QString &published, const QString &mapName, bool explicitRequest, bool *cancelled) {
    if (cancelled) *cancelled = false;
    if (published.trimmed().isEmpty()) return false;
    if (m_installing) return false;

    if (m_versionsJson.isEmpty()) {
        if (!explicitRequest) return false;
        fetchVersions([this, published, mapName]() {
            if (m_versionsJson.isEmpty())
                Dialogs::warning(this, tr("Download matching client"), tr("Could not load the version list. Check your internet connection and try again.\n%1").arg(m_versionsError));
            else
                offerMapClient(published, mapName, true);
        });
        return false;
    }

    const QList<Version> catalog = InstallDialog::parse(m_versionsJson);
    const std::optional<Version> best = InstallDialog::bestForDate(catalog, published);
    if (!best) {
        if (explicitRequest)
            Dialogs::information(this, tr("Download matching client"), tr("No matching KoGaMa client version was found for this map."));
        return false;
    }

    const int bestYear = InstallDialog::yearOf(*best);
    bool yearOk = false;
    const int mapYear = published.trimmed().left(4).toInt(&yearOk);

    // Check if the user already has a client installed for the matching year
    QHash<QString, int> versionYears;
    for (const Version &v : catalog) {
        if (!v.version.isEmpty() && v.timestamp > 0 && !versionYears.contains(v.version))
            versionYears.insert(v.version, InstallDialog::yearOf(v));
    }

    QString installedPath;
    QString installedName;
    for (int row = 0; row < instances->rowCount(); ++row) {
        const QModelIndex idx = instances->index(row, 0);
        const QString ver = idx.data(VersionRole).toString();
        const int yr = versionYears.value(ver, 0);
        if (ver == best->version || (bestYear > 0 && yr == bestYear)) {
            installedPath = idx.data(Qt::UserRole).toString();
            installedName = versionTitle(idx.data(NameRole).toString(), ver);
            if (installedPath == m_activePath) break;
        }
    }

    if (!installedPath.isEmpty()) {
        if (explicitRequest) {
            if (installedPath == m_activePath) {
                Dialogs::information(this, tr("Download matching client"),
                    tr("You are already using a %1 client (%2).").arg(QString::number(bestYear), installedName));
            } else if (Dialogs::question(this, tr("Download matching client"),
                    tr("You already have a %1 client installed (%2). Switch to it now?").arg(QString::number(bestYear), installedName)) == QMessageBox::Yes) {
                launchInstance(installedPath);
            }
        }
        return false;
    }

    if (!explicitRequest) {
        if (!Settings::askMapClientVersion() || m_skippedClientYears.contains(bestYear))
            return false;
    }

    const QString label = mapName.isEmpty() ? tr("This map") : mapName;
    const QString yearText = yearOk ? QString::number(mapYear) : QString::number(bestYear);
    const QString body = (yearOk && bestYear == mapYear)
        ? tr("\"%1\" is from %2.\n\nWould you like to also download the matching KoGaMa %3 client (%4, %5)?")
            .arg(label, yearText, best->version, best->date, best->download)
        : tr("\"%1\" is from %2.\n\nWould you like to also download the closest KoGaMa %3 client (%4, %5)?")
            .arg(label, yearText, best->version, best->date, best->download);

    QMessageBox box(QMessageBox::Question, tr("Download matching client"), body, QMessageBox::NoButton, this);
    box.setTextFormat(Qt::PlainText);
    QPushButton *downloadBtn = box.addButton(explicitRequest ? tr("Download") : tr("Download map && client"), QMessageBox::AcceptRole);
    QPushButton *mapOnlyBtn = explicitRequest ? nullptr : box.addButton(tr("Map only"), QMessageBox::RejectRole);
    QPushButton *cancelBtn = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(explicitRequest ? downloadBtn : mapOnlyBtn);

    QCheckBox *dontAsk = nullptr;
    if (!explicitRequest) {
        dontAsk = new QCheckBox(tr("Don't ask again when adding maps"), &box);
        box.setCheckBox(dontAsk);
    }

    box.exec();
    if (box.clickedButton() == cancelBtn) {
        if (cancelled) *cancelled = true;
        return false;
    }
    if (box.clickedButton() != downloadBtn && (!mapOnlyBtn || box.clickedButton() != mapOnlyBtn))
        return false;
    if (dontAsk && dontAsk->isChecked())
        Settings::setAskMapClientVersion(false);
    if (mapOnlyBtn && box.clickedButton() == mapOnlyBtn) {
        m_skippedClientYears.insert(bestYear);
        return false;
    }

    m_installing = true;
    ui->actionInstall->setEnabled(false);
    ui->addVersionButton->setEnabled(false);
    ui->firstVersionButton->setEnabled(false);
    ui->noVersionsButton->setEnabled(false);

    InstallProgressDialog progress(*best, best->version, this);
    const bool ok = progress.exec() == QDialog::Accepted;

    m_installing = false;
    ui->actionInstall->setEnabled(true);
    ui->addVersionButton->setEnabled(true);
    ui->firstVersionButton->setEnabled(true);
    ui->noVersionsButton->setEnabled(true);

    if (!ok) return false;

    const QString newPath = progress.installedPath();
    if (!newPath.isEmpty()) {
        if (!(m_worlds && m_worlds->hasRunningGames()) && !hasRemoteGames()) {
            loadInstances(newPath);
            launchInstance(newPath);
        } else {
            loadInstances(m_activePath);
        }
    }
    return true;
}

QProcess *MainWindow::launchWorldWithPicker(int worldId, const QString &worldName, const QString &published, const QString &mode) {
    QString publishedDate = published.trimmed();
    if (publishedDate.isEmpty())
        publishedDate = Settings::worldPublishedDate(worldId);
    if (publishedDate.isEmpty() && !worldName.isEmpty()) {
        publishedDate = Settings::lookupCachedArchiveMapDate(worldName);
        if (!publishedDate.isEmpty())
            Settings::setWorldPublishedDate(worldId, publishedDate);
    }

    const QList<Version> catalog = InstallDialog::parse(m_versionsJson);
    const std::optional<Version> best = publishedDate.isEmpty() ? std::nullopt : InstallDialog::bestForDate(catalog, publishedDate);
    const int bestYear = best ? InstallDialog::yearOf(*best) : 0;
    bool yearOk = false;
    int mapYear = publishedDate.left(4).toInt(&yearOk);
    if (!yearOk || mapYear < 2011 || mapYear > 2100) mapYear = bestYear;

    QHash<QString, int> versionYears;
    for (const Version &v : catalog) {
        if (!v.version.isEmpty() && v.timestamp > 0 && !versionYears.contains(v.version))
            versionYears.insert(v.version, InstallDialog::yearOf(v));
    }

    struct PickerRow {
        bool downloadable = false;
        QString path;
        QString version;
        QString title;
        QString unity;
        QString status;
        QIcon icon;
        bool recommended = false;
        bool current = false;
    };

    bool hasInstalledRecommended = false;
    QString installedRecommendedVersion;
    if (best) {
        for (int row = 0; row < instances->rowCount(); ++row) {
            const QModelIndex idx = instances->index(row, 0);
            const QString ver = idx.data(VersionRole).toString();
            const int yr = versionYears.value(ver, 0);
            const bool exact = (ver == best->version);
            const bool sameYear = (bestYear > 0 && yr == bestYear);
            if (exact || sameYear) {
                hasInstalledRecommended = true;
                if (exact || installedRecommendedVersion.isEmpty())
                    installedRecommendedVersion = ver;
            }
        }
    }

    QList<PickerRow> rows;
    if (best && !hasInstalledRecommended) {
        PickerRow r;
        r.downloadable = true;
        r.version = best->version;
        r.title = tr("KoGaMa %1").arg(best->version);
        r.unity = best->unity;
        r.status = tr("Recommended (Download)");
        r.icon = Theme::icon(":/install.png");
        r.recommended = true;
        rows.append(std::move(r));
    }

    QList<PickerRow> installedRows;
    for (int row = instances->rowCount() - 1; row >= 0; --row) {
        const QModelIndex idx = instances->index(row, 0);
        PickerRow r;
        r.path = idx.data(Qt::UserRole).toString();
        r.version = idx.data(VersionRole).toString();
        r.title = versionTitle(idx.data(NameRole).toString(), r.version);
        r.unity = idx.data(UnityRole).toString();
        r.icon = idx.data(Qt::DecorationRole).value<QIcon>();
        r.current = (r.path == m_activePath);
        if (best) {
            const int yr = versionYears.value(r.version, 0);
            r.recommended = (r.version == best->version) || (bestYear > 0 && yr == bestYear);
        }
        if (r.recommended && r.current)
            r.status = tr("Recommended") + QStringLiteral(" \u2022 ") + tr("Current");
        else if (r.recommended)
            r.status = tr("Recommended");
        else if (r.current)
            r.status = tr("Current");
        else
            r.status = tr("Installed");
        installedRows.append(std::move(r));
    }

    std::stable_sort(installedRows.begin(), installedRows.end(), [&best](const PickerRow &a, const PickerRow &b) {
        const bool aExact = best && a.version == best->version;
        const bool bExact = best && b.version == best->version;
        if (aExact != bExact) return aExact;
        if (a.recommended != b.recommended) return a.recommended;
        if (a.current != b.current) return a.current;
        return false;
    });

    for (PickerRow &r : installedRows)
        rows.append(std::move(r));
    if (rows.isEmpty()) return nullptr;

    const bool isEdit = (mode == "edit");
    const QString primaryLaunch = isEdit ? tr("Build") : tr("Play");
    const QString primaryDownload = isEdit ? tr("Download & Build") : tr("Download & Play");

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Choose version"));
    dlg.setWindowIcon(Theme::icon(":/launch.png"));
    dlg.resize(520, 340);

    auto *layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    const QString displayWorld = worldName.isEmpty() ? QStringLiteral("#%1").arg(worldId) : worldName;
    QString headerText;
    if (best) {
        const QString recVer = !installedRecommendedVersion.isEmpty() ? installedRecommendedVersion : best->version;
        headerText = mapYear > 0
            ? tr("Recommended for \"%1\" (%2): KoGaMa %3").arg(displayWorld, QString::number(mapYear), recVer)
            : tr("Recommended for \"%1\": KoGaMa %2").arg(displayWorld, recVer);
    } else {
        headerText = tr("Choose a KoGaMa version for \"%1\":").arg(displayWorld);
    }
    auto *header = new QLabel(headerText, &dlg);
    header->setWordWrap(true);
    QFont boldFont = header->font();
    boldFont.setBold(true);
    header->setFont(boldFont);
    layout->addWidget(header);

    auto *tree = new QTreeWidget(&dlg);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setAllColumnsShowFocus(true);
    tree->setColumnCount(3);
    tree->setHeaderLabels({tr("Version"), QStringLiteral("Unity"), tr("Status")});
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);

    for (int i = 0; i < rows.size(); ++i) {
        const PickerRow &r = rows[i];
        auto *item = new QTreeWidgetItem(tree, {r.title, r.unity, r.status});
        item->setIcon(0, r.icon);
        item->setData(0, Qt::UserRole, i);
        if (r.recommended) {
            QFont f = item->font(0);
            f.setBold(true);
            item->setFont(0, f);
            item->setFont(2, f);
        }
    }
    layout->addWidget(tree, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dlg);
    auto *okBtn = buttons->addButton(primaryLaunch, QDialogButtonBox::AcceptRole);
    okBtn->setProperty("primary", true);
    okBtn->setDefault(true);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    layout->addWidget(buttons);

    auto updateOk = [&]() {
        QTreeWidgetItem *cur = tree->currentItem();
        if (!cur) {
            okBtn->setEnabled(false);
            return;
        }
        const int idx = cur->data(0, Qt::UserRole).toInt();
        const bool valid = idx >= 0 && idx < rows.size();
        okBtn->setEnabled(valid);
        if (valid)
            okBtn->setText(rows[idx].downloadable ? primaryDownload : primaryLaunch);
    };
    connect(tree, &QTreeWidget::currentItemChanged, &dlg, [&](QTreeWidgetItem *, QTreeWidgetItem *) { updateOk(); });
    connect(tree, &QTreeWidget::itemActivated, &dlg, [&](QTreeWidgetItem *, int) { dlg.accept(); });

    tree->setCurrentItem(tree->topLevelItem(0));
    updateOk();

    if (dlg.exec() != QDialog::Accepted || !tree->currentItem())
        return nullptr;

    const int selectedIdx = tree->currentItem()->data(0, Qt::UserRole).toInt();
    if (selectedIdx < 0 || selectedIdx >= rows.size())
        return nullptr;

    const PickerRow chosen = rows[selectedIdx];
    QString chosenPath;
    if (chosen.downloadable) {
        if (!best || m_installing) return nullptr;
        m_installing = true;
        ui->actionInstall->setEnabled(false);
        ui->addVersionButton->setEnabled(false);
        ui->firstVersionButton->setEnabled(false);
        ui->noVersionsButton->setEnabled(false);

        InstallProgressDialog progress(*best, best->version, this);
        const bool ok = progress.exec() == QDialog::Accepted;

        m_installing = false;
        ui->actionInstall->setEnabled(true);
        ui->addVersionButton->setEnabled(true);
        ui->firstVersionButton->setEnabled(true);
        ui->noVersionsButton->setEnabled(true);

        if (!ok || progress.installedPath().isEmpty()) return nullptr;
        chosenPath = progress.installedPath();
        const bool keepActive = (m_worlds && m_worlds->hasRunningGames()) || hasRemoteGames();
        loadInstances(keepActive ? m_activePath : chosenPath);
    } else {
        chosenPath = chosen.path;
    }

    QString exe;
    if (!prepareInstance(chosenPath, &exe)) return nullptr;

    const QString verKey = AssetInstaller::versionOf(chosenPath);
    QProcess *server = nullptr;
    if ((!m_localReady || !m_checkedVersions.contains(verKey)) && !startLocalServer(verKey, &server))
        return nullptr;

    QString chosenVer = chosen.version;
    for (int row = 0; row < instances->rowCount(); ++row) {
        if (instances->index(row, 0).data(Qt::UserRole).toString() == chosenPath) {
            chosenVer = clientVersion(instances->item(row));
            break;
        }
    }
    m_lastWorldVersion = chosenVer;

    const bool anyRunning = (m_worlds && m_worlds->hasRunningGames()) || hasRemoteGames();
    if (!anyRunning && chosenPath != m_activePath) {
        m_activePath = chosenPath;
        Settings::setLastInstance(chosenPath);
        for (int row = 0; row < ui->versionCombo->count(); ++row) {
            if (ui->versionCombo->itemData(row).toString() == chosenPath) {
                QSignalBlocker blocker(ui->versionCombo);
                ui->versionCombo->setCurrentIndex(row);
                break;
            }
        }
        if (m_worlds) m_worlds->setInstance(chosenPath, exe, server);
        m_share->setVersion(chosenVer);
    }

    return GameLauncher::start(chosenPath, exe, LocalServerUrl, mode, worldId, this, m_worlds);
}

void MainWindow::openImport(const ImportRequest &request, bool confirm, const QUrl &thumbnailUrl) {
    if (request.kind == "map" && !request.published.isEmpty()) {
        bool cancelled = false;
        offerMapClient(request.published, request.name, false, &cancelled);
        if (cancelled) return;
    }

    const QString path = ui->versionCombo->currentData().toString();
    if (path.isEmpty()) {
        Dialogs::information(this, tr("Import"), tr("Add a game version before adding content from the website."));
        return;
    }
    if (confirm) {
        const QString question = request.kind == "map" ? tr("Add this map to your worlds?")
            : request.kind == "avatar" ? tr("Add this avatar?")
            : request.kind == "item" ? tr("Add this item to your inventory?")
            : tr("Add this model to your inventory?");
        if (Dialogs::question(this, tr("Import"), request.name.isEmpty() ? question : question + "\n\n" + request.name) != QMessageBox::Yes)
            return;
    }
    if (!launchInstance(path)) return;

    const QString client = clientVersion(instances->item(ui->versionCombo->currentIndex()));
    m_downloads->enqueue(request, thumbnailUrl, client);
    if (confirm)
        m_downloadsPopup->showBelow(m_downloadsButton);
}

void MainWindow::editServerSettings() {
    ServerDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted || !m_localReady || !m_worlds) return;
    if ((m_worlds->hasRunningGames() || hasRemoteGames())
        && Dialogs::question(this, tr("Server settings"), tr("Restart the server now? Games on it get disconnected. "
            "Otherwise the settings apply the next time it starts.")) != QMessageBox::Yes)
        return;
    m_net->get(QNetworkRequest(QUrl(LocalServerUrl + "/shutdown")));
    QTimer::singleShot(300, this, [this]() { waitForServerToStop(50); });
}

void MainWindow::waitForServerToStop(int attempts) {
    QNetworkRequest ping(QUrl(LocalServerUrl + "/ping"));
    ping.setTransferTimeout(300);
    QNetworkReply *reply = m_net->get(ping);
    connect(reply, &QNetworkReply::finished, this, [this, reply, attempts]() {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError && attempts > 0) {
            QTimer::singleShot(200, this, [this, attempts]() { waitForServerToStop(attempts - 1); });
            return;
        }
        QProcess *server = nullptr;
        QString exe;
        if (!m_worlds || !startLocalServer(AssetInstaller::versionOf(m_activePath), &server) || !prepareInstance(m_activePath, &exe))
            return;
        m_worlds->setInstance(m_activePath, exe, server);
        m_share->restart();
    });
}

void MainWindow::updateHostVersion() {
    m_share->setVersion(clientVersion(instances->item(ui->versionCombo->currentIndex())));
}

void MainWindow::fitStyle() {
    const bool retro = Theme::style() == "retro";
    const int edge = retro ? 12 : 0;
    ui->headerLayout->setContentsMargins(0, retro ? 3 : 0, 12, retro ? 3 : 0);
    ui->verticalLayout->setSpacing(retro ? 0 : 8);
    QMargins margins = ui->verticalLayout->contentsMargins();
    if (margins.left() == 12 - edge) return;
    margins.setLeft(12 - edge);
    margins.setRight(12 - edge);
    margins.setTop(edge ? 0 : 4);
    ui->verticalLayout->setContentsMargins(margins);
    if (auto *pages = ui->mainTabs->findChild<QStackedWidget *>("qt_tabwidget_stackedwidget"))
        pages->setContentsMargins(edge, 0, edge, 0);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == ui->headerBar) {
        if (event->type() == QEvent::LayoutRequest)
            QCoreApplication::postEvent(ui->menuBar, new QResizeEvent(ui->menuBar->size(), ui->menuBar->size()));
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::StyleChange)
        fitStyle();
    if (event->type() == QEvent::Resize || event->type() == QEvent::Move || event->type() == QEvent::LayoutRequest)
        placeTabStrip();
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::placeTabStrip() {
    const int top = m_share->isVisible() && Theme::style() != "retro" ? ui->mainTabs->y() : 0;
    const int bottom = ui->mainTabs->y() + ui->mainTabs->tabBar()->height();
    m_tabStrip->setGeometry(0, top, ui->centralwidget->width(), bottom - top);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    const int players = m_share->players();
    if (players > 0 && Dialogs::question(this, tr("Close launcher"),
            players == 1 ? tr("A player is in your world. Closing the launcher disconnects them. Close anyway?")
                         : tr("Players are in your world. Closing the launcher disconnects them. Close anyway?"))
            != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::joinCode(const QString &address) {
    struct Trip {
        QString path;
        QString exe;
        QString error;
        QString title;
        QStringList needs;
        int world = 0;
        int port = 0;
        bool cancelled = false;
        bool launched = false;
        bool missing = false;
    };
    const QString code = Tunnel::code(address);
    auto trip = std::make_shared<Trip>();
    QPointer<QProgressDialog> progress = new QProgressDialog(tr("Looking for %1...").arg(Tunnel::display(code)), tr("Cancel"), 0, 0, this);
    progress->setWindowTitle(tr("Join"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    progress->show();
    QPointer<Tunnel> tunnel = Tunnel::join(code, this);

    auto dismiss = [this, progress]() {
        if (!progress) return;
        progress->disconnect(this);
        progress->close();
    };
    auto launch = [this, address, code, trip, tunnel, dismiss]() {
        if (trip->launched || trip->path.isEmpty() || trip->port == 0) return;
        dismiss();
        QProcess *client = GameLauncher::start(trip->path, trip->exe, "http://127.0.0.1:" + QString::number(trip->port), "play", trip->world, this, this, code);
        if (!client) {
            if (tunnel) tunnel->stop();
            return;
        }
        trip->launched = true;
        if (m_servers->isPublic(address)) {
            DiscordPresence::join(client, address, m_servers->titleOf(address));
            m_servers->reportPlaying(client, address);
        }
        m_servers->probeThrough(address, "http://127.0.0.1:" + QString::number(trip->port), trip->world);
        client->setProperty("instancePath", trip->path);
        m_remoteClients.append(client);
        connect(client, &QProcess::finished, this, [this, client, tunnel]() {
            m_remoteClients.removeAll(client);
            if (tunnel) tunnel->stop();
            updateInstanceActions();
        });
        Settings::setLastInstance(trip->path);
        updateInstanceActions();
    };

    connect(progress, &QProgressDialog::canceled, this, [trip, tunnel]() {
        trip->cancelled = true;
        if (tunnel) tunnel->stop();
    });
    connect(tunnel, &Tunnel::said, this, [this, address, code, trip, tunnel, progress, launch](const QString &word, const QString &rest) {
        if (word == "ready") {
            trip->port = rest.section(' ', 0, 0).toInt();
            launch();
        } else if (word == "missing") {
            trip->error = tr("Nobody is hosting with the code %1 right now.").arg(Tunnel::display(code));
        } else if (word == "error") {
            trip->error = rest.startsWith("rendezvous") ? tr("Could not reach the OpenKogama P2P server. Check your internet connection.")
                : rest.startsWith("host") ? tr("Could not connect to the host. Try again in a moment.")
                : tr("Could not join: %1").arg(rest);
        } else if (word == "found") {
            const QJsonObject info = QJsonDocument::fromJson(rest.toUtf8()).object();
            m_servers->showFound(address, info);
            const GameServer host{QString(), address, QString(), {}, Tunnel::clients(info)};
            int row = ui->versionCombo->currentIndex();
            if (row < 0 || !host.accepts(clientVersion(instances->item(row)))) {
                row = -1;
                for (int candidate = instances->rowCount() - 1; candidate >= 0 && row < 0; --candidate)
                    if (host.accepts(clientVersion(instances->item(candidate)))) row = candidate;
            }
            if (row < 0) {
                trip->missing = true;
                trip->needs = host.clients;
                trip->title = info.value("title").toString().trimmed();
                if (tunnel) tunnel->stop();
                return;
            }
            const QString path = instances->item(row)->data(Qt::UserRole).toString();
            QString exe;
            if (!launchInstance(path) || !prepareInstance(path, &exe)) {
                trip->cancelled = true;
                if (tunnel) tunnel->stop();
                return;
            }
            trip->path = path;
            trip->exe = exe;
            trip->world = info.value("world").toInt();
            if (progress) progress->setLabelText(tr("Connecting to %1...").arg(info.value("title").toString().left(40).toHtmlEscaped()));
            launch();
        }
    });
    connect(tunnel, &Tunnel::ended, this, [this, address, trip, tunnel, dismiss]() {
        dismiss();
        if (tunnel) tunnel->deleteLater();
        if (trip->missing)
            offerVersion(trip->needs, trip->title, [this, address]() { joinCode(address); });
        else if (!trip->launched && !trip->cancelled)
            Dialogs::information(this, tr("Join"), trip->error.isEmpty() ? tr("Could not connect to the host.") : trip->error);
    });
}
