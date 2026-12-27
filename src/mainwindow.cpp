#include "mainwindow.h"
#include "dialogs.h"
#include "account.h"
#include "archivepage.h"
#include "chatdock.h"
#include "eventpage.h"
#include "friendspanel.h"
#include "social.h"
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
#include "tilegrid.h"
#include "updater.h"
#include "webplayerruntime.h"
#include "regama.h"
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
#include <QScrollBar>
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
#include <QCursor>
#include <QThreadPool>
#include <QPainter>
#include <QImage>
#include <QGridLayout>
#include <QSystemTrayIcon>
#include <QPushButton>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QVersionNumber>
#include <QProgressDialog>
#include <algorithm>
#include <memory>
#include <optional>

static constexpr int NameRole = Qt::UserRole + 1;
static constexpr int VersionRole = Qt::UserRole + 2;
static constexpr int UnityRole = Qt::UserRole + 3;
static constexpr int RegamaRole = Qt::UserRole + 4;
static constexpr int NarrowBelow = 900;
static constexpr int PanelGap = 12;
static constexpr int RoomAboveChat = 170;
static constexpr int ScrollGap = 4;
static constexpr int PlacesShown = 3;
static constexpr int NotificationMs = 8000;

static QString clientVersion(const QStandardItem *item) {
    if (!item) return {};
    const QString version = item->data(VersionRole).toString();
    return version.isEmpty() && item->data(UnityRole).toString().startsWith("3.4") ? "2012" : version;
}

static bool joinsAnywhere(const QStandardItem *item) {
    return item && item->data(RegamaRole).toString().isEmpty();
}

static QString versionTitle(const QString &name, const QString &version, const QString &regama) {
    if (!regama.isEmpty()) return name == regama ? name : name + " (" + regama + ")";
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

static bool inCorner(const QPixmap &icon) {
    const QImage image = icon.toImage();
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if ((x >= image.width() / 2 || y >= image.height() / 2) && qAlpha(image.pixel(x, y)) > 0) return false;
    return true;
}

static QIcon instanceIcon(const QDir &dir, const QFileIconProvider &provider) {
    const QString cached = dir.filePath("icon.png");
    if (const QPixmap saved(cached); !saved.isNull() && !inCorner(saved)) return QIcon(saved);
    const QString exe = dir.entryList({"*.exe"}, QDir::Files).value(0);
    if (exe.isEmpty()) return unknownIcon();
    const QIcon icon = provider.icon(QFileInfo(dir.filePath(exe)));
    QPixmap pixmap = icon.pixmap(64);
    if (pixmap.isNull()) return unknownIcon();
    if (inCorner(pixmap)) pixmap = icon.pixmap(QSize(48, 48), 1);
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

static void warmFonts(QFont font) {
    font.setBold(true);
    QThreadPool::globalInstance()->start([font]() {
        QImage canvas(64, 32, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&canvas);
        painter.setFont(font);
        painter.drawText(canvas.rect(), Qt::AlignCenter, QString::fromUtf16(u"\u2267\u25e1\u2122\u65e5\U0001f3ae"));
    });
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
    connect(m_event, &EventPage::importRequested, this, [this](const ImportRequest &request, const QUrl &thumbnailUrl) {
        openImport(request, false, thumbnailUrl);
    });
    connect(m_event, &EventPage::playRequested, this, &MainWindow::playEventMap);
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
    addSocial();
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
    ui->menuFile->addAction(m_showFriends);
    retranslate();
    Theme::decorate(ui->actionLaunch, "play");
    Theme::decorate(ui->actionInstall, "plus");
    Theme::decorate(ui->actionSettings, "cog");
    Theme::decorate(m_serverSettings, "server");
    Theme::decorate(m_showFriends, "users");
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
        placeSocial();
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
    warmFonts(font());
    if (ui->versionCombo->currentIndex() >= 0)
        QTimer::singleShot(0, this, [this]() {
            if (m_autoLaunch) startInBackground();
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
    m_showFriends->setText(Settings::friendsShown() ? tr("Hide friends list") : tr("Show friends list"));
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
        const QString regama = Regama::titleOf(meta);
        if (name.isEmpty()) name = !regama.isEmpty() ? regama : version.isEmpty() ? folder : version;

        const QIcon icon = instanceIcon(instanceDir, iconProvider);
        auto *item = new QStandardItem(icon, name);
        item->setToolTip(regama.isEmpty() ? tr("KoGaMa %1").arg(version) : regama);
        item->setData(instanceDir.path(), Qt::UserRole);
        item->setData(name, NameRole);
        item->setData(version, VersionRole);
        item->setData(meta.value("unityVersion").toString(), UnityRole);
        item->setData(regama, RegamaRole);
        instances->appendRow(item);
        ui->versionCombo->addItem(icon, versionTitle(name, version, regama), instanceDir.path());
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
    DiscordPresence::onChange({});
    if (m_starting) m_starting->disconnect(this);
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
            InstallProgressDialog progress(version, chosen.size() == 1 ? dialog.instanceName() : version.title(), this);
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
        ui->versionCombo->setItemText(row, versionTitle(name, version, item->data(RegamaRole).toString()));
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
    if (m_worlds && path == m_activePath) return true;
    if (!server) server = std::exchange(m_startedServer, nullptr);

    if (!m_worlds) {
        m_worlds = new WorldsDialog(path, exe, server, this);
        m_worlds->setHeads([this]() { return m_social->connected() && m_friends->isVisible(); });
        connect(m_worlds, &WorldsDialog::headChosen, m_friends, &FriendsPanel::setPicture);
        connect(m_worlds, &WorldsDialog::hostRequested, this, [this](int world, const QString &name, QProcess *client) {
            m_hostClient = client;
            m_share->share(world, name, clientVersion(instances->item(ui->versionCombo->currentIndex())));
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
    placeSocial();
    updateInstanceActions();
    updatePlayPage();
    updateHostVersion();
    return true;
}

bool MainWindow::startLocalServer(const QString &version, QProcess **server) {
    if (m_starting) {
        m_starting->setProperty("embedded", false);
        m_starting->style()->unpolish(m_starting);
        m_starting->style()->polish(m_starting);
        m_starting->setParent(this, Qt::Dialog);
        if (m_starting->exec() != QDialog::Accepted) return false;
        if (m_checkedVersions.contains(version)) return true;
    }
    LaunchDialog launch(version, this);
    if (launch.exec() != QDialog::Accepted) return false;
    *server = launch.server();
    m_checkedVersions.insert(version);
    m_localReady = true;
    return true;
}

void MainWindow::startInBackground() {
    const QString path = ui->versionCombo->currentData().toString();
    QString exe;
    if (path.isEmpty() || m_starting || m_worlds || !prepareInstance(path, &exe)) return;
    const QString version = AssetInstaller::versionOf(path);
    m_startingPage = new QWidget(ui->playStack);
    auto *layout = new QGridLayout(m_startingPage);
    m_starting = new LaunchDialog(version, m_startingPage);
    m_starting->setWindowFlags(Qt::Widget);
    m_starting->setProperty("embedded", true);
    layout->addWidget(m_starting, 0, 0, Qt::AlignCenter);
    m_starting->show();
    ui->playStack->addWidget(m_startingPage);
    ui->playStack->setCurrentWidget(m_startingPage);
    connect(m_starting, &QDialog::finished, this, [this, version](int result) {
        if (result == QDialog::Accepted) {
            m_startedServer = m_starting->server();
            m_checkedVersions.insert(version);
            m_localReady = true;
        }
        started(result);
    });
}

void MainWindow::started(int result) {
    const bool waited = m_starting->isModal();
    m_starting->deleteLater();
    m_starting = nullptr;
    m_startingPage->deleteLater();
    m_startingPage = nullptr;
    ui->playStack->setCurrentIndex(0);
    if (result != QDialog::Accepted || waited) return;
    const QString path = ui->versionCombo->currentData().toString();
    if (!m_checkedVersions.contains(AssetInstaller::versionOf(path))) startInBackground();
    else launchInstance(path);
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
            if (joinsAnywhere(instances->item(row)) && server.accepts(clientVersion(instances->item(row)))) match = row;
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
    client->setProperty("joined", address);
    m_remoteClients.append(client);
    connect(client, &QProcess::finished, this, [this, client]() {
        m_remoteClients.removeAll(client);
        updateInstanceActions();
    });
    Settings::setLastInstance(path);
    updateInstanceActions();
}

void MainWindow::playEventMap(const EventMap &map) {
    const QString path = ui->versionCombo->currentData().toString();
    if (path.isEmpty()) {
        Dialogs::information(this, tr("Play"), tr("Add a game version first, then play the maps."));
        return;
    }
    if (hasRemoteGames()) {
        Dialogs::information(this, tr("Play"), tr("Close the game before starting another map."));
        return;
    }
    QString exe;
    if (!launchInstance(path) || !prepareInstance(path, &exe)) return;
    auto *game = new EventGame(map, path, exe, this);
    connect(game, &EventGame::launched, this, [this, path](QProcess *client) {
        client->setProperty("instancePath", path);
        m_remoteClients.append(client);
        connect(client, &QProcess::finished, this, [this, client]() {
            m_remoteClients.removeAll(client);
            updateInstanceActions();
        });
        updateInstanceActions();
    });
    m_event->follow(game);
    game->start();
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
            installedName = versionTitle(idx.data(NameRole).toString(), ver, idx.data(RegamaRole).toString());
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
    ui->headerLayout->setContentsMargins(0, retro ? 3 : 0, retro ? 6 : 12, retro ? 3 : 0);
    ui->headerLayout->setSpacing(retro ? 6 : 8);
    ui->verticalLayout->setSpacing(retro ? 0 : 8);
    QMargins margins = ui->verticalLayout->contentsMargins();
    if (margins.left() == 12 - edge) return;
    margins.setLeft(12 - edge);
    margins.setRight(12 - edge);
    margins.setTop(edge ? 0 : 4);
    ui->verticalLayout->setContentsMargins(margins);
    placeSocial();
}

void MainWindow::addSocial() {
    m_social = new Social(this);
    m_friends = new FriendsPanel(m_social, ui->centralwidget);
    m_friends->setInvite([this](QString *title) { return inviteAddress(title); });
    m_friends->setPictureOf([this](const QString &address) {
        QPixmap picture;
        picture.loadFromData(m_servers->pictureOf(address));
        return picture;
    });
    m_chats = new ChatDock(m_social, m_friends, [this](const QString &address) {
        return ChatWindow::Place{m_servers->pictureOf(address), m_servers->playersOf(address)};
    }, ui->centralwidget);
    m_showFriends = new QAction(this);
    connect(m_showFriends, &QAction::triggered, this, [this]() {
        Settings::setFriendsShown(!Settings::friendsShown());
        placeSocial();
    });
    connect(m_social, &Social::changed, this, &MainWindow::placeSocial);
    connect(m_chats, &ChatDock::rearranged, this, &MainWindow::placeSocial);
    m_friends->setHeadReady([this]() { return m_worlds && m_worlds->hasActiveAvatar(); });
    connect(m_friends, &FriendsPanel::headRequested, this, [this]() {
        if (m_worlds) m_worlds->chooseHead();
    });
    connect(m_friends, &FriendsPanel::foldRequested, this, [this]() {
        Settings::setFriendsCollapsed(!Settings::friendsCollapsed());
        placeSocial();
    });
    connect(m_friends, &FriendsPanel::chatRequested, m_chats, &ChatDock::open);
    connect(m_friends, &FriendsPanel::joinRequested, this, &MainWindow::joinFriend);
    connect(m_friends, &FriendsPanel::placeRequested, this, [this](const QString &address) {
        m_servers->select(address);
        ui->mainTabs->setCurrentWidget(m_servers);
    });
    connect(m_servers, &ServersPage::publicChanged, this, [this]() {
        placeSocial();
        m_friends->rebuildSoon();
        m_chats->redraw();
    });
    connect(m_chats, &ChatDock::joinRequested, this, &MainWindow::joinFriend);
    connect(m_chats, &ChatDock::importRequested, this, [this](const ImportRequest &request) { openImport(request); });
    connect(m_chats, &ChatDock::unreadMessage, this, [this](qint64, const QString &name) { notify(name, tr("New message")); });
    connect(m_social, &Social::startedPlaying, this, [this](qint64 id) {
        const Friend *person = m_social->friendOf(id);
        if (!person || isActiveWindow() || Settings::socialMuted(QStringLiteral("friend-%1").arg(id))) return;
        notify(person->name, person->title.isEmpty() ? tr("Started playing") : tr("Plays %1").arg(person->title));
    });
    connect(m_archive, &ArchivePage::shareRequested, this, &MainWindow::shareWithFriend);
    DiscordPresence::onChange([this]() {
        const DiscordPresence::Playing playing = DiscordPresence::playing();
        m_social->setActivity(playing.kind, playing.title, playing.address);
    });
}

void MainWindow::placeSocial() {
    const bool shown = m_social->available() && Settings::friendsShown();
    const bool small = width() < NarrowBelow;
    const bool narrow = small || Settings::friendsCollapsed();
    const int panel = !shown ? 0 : narrow ? FriendsPanel::Narrow : FriendsPanel::Wide;
    const int edge = Theme::style() == "retro" ? 12 : 0;
    const QRect area = ui->centralwidget->rect();
    const int top = ui->mainTabs->y() + ui->mainTabs->tabBar()->height();
    const QSize chat = m_chats->openSize();
    const QList<TileList *> lists = ui->mainTabs->findChildren<TileList *>();
    const QWidget *page = ui->mainTabs->currentWidget();
    const bool around = !chat.isEmpty() && area.height() - top - FriendsPanel::BarHeight - chat.height() >= RoomAboveChat
        && std::any_of(lists.begin(), lists.end(), [page](TileList *list) { return list->isVisibleTo(page) && page->isAncestorOf(list); });
    const int lane = around ? PanelGap + ui->verticalLayout->contentsMargins().right() + lists.first()->verticalScrollBar()->sizeHint().width() + ScrollGap : 0;
    if (auto *pages = ui->mainTabs->findChild<QStackedWidget *>("qt_tabwidget_stackedwidget"))
        pages->setContentsMargins(edge, 0, (shown ? panel + PanelGap : edge) + (around ? 0 : chat.width()), 0);
    for (TileList *list : lists) list->setChat(ui->centralwidget, around ? QSize(panel + lane + chat.width(), FriendsPanel::BarHeight + chat.height()) : QSize(0, 0));
    m_showFriends->setVisible(m_social->available());
    m_showFriends->setText(Settings::friendsShown() ? tr("Hide friends list") : tr("Show friends list"));
    m_friends->setNarrow(narrow, !small);
    m_friends->setVisible(shown);
    m_friends->setGeometry(area.width() - panel, top, panel, area.height() - top);
    QList<FriendsPanel::Place> places;
    if (page != m_servers)
        for (const ServersPage::PublicServer &server : m_servers->busiest(PlacesShown)) places.append({server.address, server.title, server.players});
    m_friends->setPlaces(places);
    m_servers->setFollowed(shown && m_friends->needsPlaces());
    m_chats->setArea(QRect(0, top, area.width() - panel - lane, area.height() - top - (around ? FriendsPanel::BarHeight : 0)),
        shown ? QPoint() : QPoint(area.width() - PanelGap, area.height() - FriendsPanel::BarHeight));
}

QString MainWindow::inviteAddress(QString *title) const {
    for (auto client = m_remoteClients.crbegin(); client != m_remoteClients.crend(); ++client) {
        if (!*client || (*client)->state() == QProcess::NotRunning) continue;
        const QString address = (*client)->property("joined").toString();
        *title = m_servers->titleOf(address);
        return address;
    }
    *title = m_share->title();
    return m_share->address();
}

void MainWindow::joinFriend(const QString &address, const QString &title) {
    if (address.isEmpty()) return;
    const QString host = Tunnel::isAddress(address) ? Tunnel::display(Tunnel::code(address)) : QUrl(address).host();
    const QString shown = title.isEmpty() ? host : tr("%1 (%2)").arg(title, host);
    if (!m_servers->isPublic(address)
        && Dialogs::question(this, tr("Join"), tr("Join %1?").arg(shown.toHtmlEscaped())) != QMessageBox::Yes)
        return;
    joinServer(address);
}

void MainWindow::shareWithFriend(const ImportRequest &request) {
    const QString link = Links::importLink(request);
    if (link.isEmpty()) {
        Dialogs::information(this, tr("Send to a friend"), tr("This one cannot be sent."));
        return;
    }
    QMenu menu(this);
    for (const Crew &crew : m_social->crews()) {
        const qint64 chat = crew.chat;
        Theme::decorate(menu.addAction(QString(crew.name).replace('&', "&&"), this, [this, chat, request, link]() { m_friends->share(0, chat, request.name, link); }), "users");
    }
    for (const Friend &person : m_social->friends()) {
        const qint64 id = person.id;
        Theme::decorate(menu.addAction(QString(person.name).replace('&', "&&"), this, [this, id, request, link]() { m_friends->share(id, 0, request.name, link); }), "user");
    }
    if (menu.isEmpty()) {
        Dialogs::information(this, tr("Send to a friend"), tr("Add a friend first."));
        return;
    }
    menu.exec(QCursor::pos());
}

void MainWindow::notify(const QString &title, const QString &text) {
    if (!Settings::socialNotifications() || !QSystemTrayIcon::supportsMessages()) return;
    if (!m_tray) {
        m_tray = new QSystemTrayIcon(windowIcon(), this);
        auto show = [this]() {
            if (isMinimized()) showNormal();
            raise();
            activateWindow();
        };
        connect(m_tray, &QSystemTrayIcon::messageClicked, this, show);
        connect(m_tray, &QSystemTrayIcon::activated, this, show);
    }
    m_tray->setToolTip(windowTitle());
    m_tray->show();
    m_tray->showMessage(title, text, windowIcon(), NotificationMs);
    QTimer::singleShot(NotificationMs * 2, m_tray, &QSystemTrayIcon::hide);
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
    placeSocial();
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
        client->setProperty("joined", address);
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
            if (!joinsAnywhere(instances->item(row)) || !host.accepts(clientVersion(instances->item(row)))) {
                row = -1;
                for (int candidate = instances->rowCount() - 1; candidate >= 0 && row < 0; --candidate)
                    if (joinsAnywhere(instances->item(candidate)) && host.accepts(clientVersion(instances->item(candidate)))) row = candidate;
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
