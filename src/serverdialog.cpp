#include "serverdialog.h"
#include "admintabs.h"
#include "paths.h"
#include "pluginspage.h"
#include "serverconfigdialog.h"
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QStyle>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace {
constexpr int MaxTitle = 40;
constexpr int MaxRules = 10;
constexpr int MaxRule = 100;
constexpr int MaxPicture = 256 * 1024;
const QSize PictureSize(800, 320);
const QSize PreviewSize(200, 80);
constexpr auto PictureName = "thumbnail.jpg";

QString dataFile(const QString &name)
{
    return QDir(Paths::serverData()).filePath(name);
}

QByteArray jpeg(const QImage &image)
{
    const QImage flat = image.convertToFormat(QImage::Format_RGB32);
    for (const int quality : {85, 75, 65, 55, 45}) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (flat.save(&buffer, "JPG", quality) && bytes.size() <= MaxPicture) return bytes;
    }
    return {};
}

void gap(QFormLayout *layout)
{
    auto *space = new QWidget(layout->parentWidget());
    space->setFixedHeight(10);
    layout->addRow(space);
}

QFormLayout *form(QWidget *page)
{
    auto *layout = new QFormLayout(page);
    layout->setContentsMargins(0, 12, 0, 0);
    layout->setVerticalSpacing(8);
    layout->setHorizontalSpacing(16);
    layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return layout;
}
}

ServerDialog::ServerDialog(QWidget *parent)
    : QDialog(parent), m_status(new QLabel(this))
{
    setWindowTitle(tr("Server"));
    resize(580, 500);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);
    auto *tabs = new QTabWidget(this);
    tabs->setObjectName("serverTabs");
    tabs->addTab(generalPage(), tr("General"));
    auto *adminStatus = new QLabel(this);
    adminStatus->setObjectName("adminStatus");
    adminStatus->setWordWrap(true);
    adminStatus->hide();
    auto *admin = new AdminTabs(tabs, adminStatus);
    Q_UNUSED(admin);
    auto *plugins = new PluginsPage(tabs);
    tabs->addTab(plugins, tr("Plugins"));
    tabs->addTab(advancedPage(), tr("Advanced"));
    layout->addWidget(tabs, 1);
    auto *adminArea = new QWidget(this);
    auto *adminLayout = new QVBoxLayout(adminArea);
    adminLayout->setContentsMargins(0, 0, 0, 0);
    adminLayout->addWidget(adminStatus);
    layout->addWidget(adminArea);
    m_status->setObjectName("serverStatus");
    m_status->setWordWrap(true);
    m_status->hide();
    layout->addWidget(m_status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Close, this);
    auto *confirm = buttons->button(QDialogButtonBox::Save);
    confirm->setProperty("primary", true);
    confirm->style()->polish(confirm);
    connect(buttons, &QDialogButtonBox::accepted, this, &ServerDialog::save);
    connect(buttons, &QDialogButtonBox::rejected, this, [this]() {
        if (m_fileEdited) accept();
        else reject();
    });
    layout->addWidget(buttons);

    const auto showAdmin = [tabs, adminArea, confirm, plugins](int index) {
        const bool settings = index == 0 || index == tabs->count() - 1;
        adminArea->setVisible(!settings && tabs->widget(index) != plugins);
        confirm->setVisible(settings);
    };
    connect(tabs, &QTabWidget::currentChanged, this, showAdmin);
    showAdmin(tabs->currentIndex());
    load();
}

QWidget *ServerDialog::generalPage()
{
    auto *page = new QWidget(this);
    QFormLayout *layout = form(page);

    m_title = new QLineEdit(page);
    m_title->setMaxLength(MaxTitle);
    m_title->setPlaceholderText(tr("OpenKogama"));
    layout->addRow(tr("Name:"), m_title);

    m_picture = new QLabel(page);
    m_picture->setObjectName("serverPicture");
    m_picture->setFixedSize(PreviewSize);
    m_picture->setAlignment(Qt::AlignCenter);
    auto *choose = new QPushButton(tr("Choose..."), page);
    m_removePicture = new QPushButton(tr("Remove"), page);
    auto *pictureButtons = new QVBoxLayout;
    pictureButtons->setSpacing(6);
    pictureButtons->addWidget(choose);
    pictureButtons->addWidget(m_removePicture);
    pictureButtons->addStretch();
    auto *pictureRow = new QHBoxLayout;
    pictureRow->setSpacing(8);
    pictureRow->addWidget(m_picture);
    pictureRow->addLayout(pictureButtons);
    pictureRow->addStretch();
    layout->addRow(tr("Picture:"), pictureRow);
    connect(choose, &QPushButton::clicked, this, &ServerDialog::choosePicture);
    connect(m_removePicture, &QPushButton::clicked, this, [this]() {
        m_newPicture = QImage();
        m_dropPicture = true;
        showPicture();
    });

    m_public = new QCheckBox(tr("Show it to everyone under Public on the Servers tab"), page);
    layout->addRow(tr("Public list:"), m_public);

    m_accounts = new QComboBox(page);
    m_accounts->addItem(tr("Everyone, accounts keep their name"), QStringLiteral("optional"));
    m_accounts->addItem(tr("Only players with an OpenKogama account"), QStringLiteral("online"));
    m_accounts->addItem(tr("Everyone, without accounts"), QStringLiteral("offline"));
    layout->addRow(tr("Who can join:"), m_accounts);

    m_joinMode = new QComboBox(page);
    m_joinMode->addItem(tr("Play mode"), QStringLiteral("play"));
    m_joinMode->addItem(tr("Build mode, everyone builds together"), QStringLiteral("build"));
    layout->addRow(tr("Players start in:"), m_joinMode);

    m_keep = new QCheckBox(tr("Keep what players change in play mode"), page);
    m_mixed = new QCheckBox(tr("Let all game versions play in one world"), page);
    layout->addRow(tr("World:"), m_keep);
    layout->addRow(QString(), m_mixed);

    m_rules = new QPlainTextEdit(page);
    m_rules->setObjectName("serverRules");
    m_rules->setPlaceholderText(tr("One rule per line, for example: No griefing"));
    m_rules->setFixedHeight(m_rules->fontMetrics().lineSpacing() * 5 + 12);
    layout->addRow(tr("Rules:"), m_rules);

    auto *hint = new QLabel(tr("Saving restarts the server on this computer."), page);
    hint->setObjectName("serverHint");
    hint->setWordWrap(true);
    layout->addRow(QString(), hint);
    return page;
}

QWidget *ServerDialog::advancedPage()
{
    auto *page = new QWidget(this);
    QFormLayout *layout = form(page);
    const QList<QPair<QString, QString>> protection = {
        {"antiCheatCrash", tr("Remove text that crashes the game")},
        {"antiCheatSpam", tr("Limit chat, building and vehicle spam")},
        {"antiCheatSpoof", tr("Stop players from writing as someone else")},
        {"antiCheatBuild", tr("Allow editor actions only in build mode")}};
    const QList<QPair<QString, QString>> profile = {
        {"playerSettings", tr("Mouse and graphics settings")},
        {"playerAvatars", tr("The avatar they use")},
        {"playerInventory", tr("Models from their inventory")}};
    for (const auto &[group, label] : {qMakePair(protection, tr("Protection:")), qMakePair(profile, tr("From each player's launcher:"))}) {
        if (layout->rowCount() > 0) gap(layout);
        for (qsizetype i = 0; i < group.size(); ++i) {
            auto *box = new QCheckBox(group[i].second, page);
            m_switches.append({group[i].first, box});
            layout->addRow(i == 0 ? label : QString(), box);
        }
    }
    auto *edit = new QPushButton(tr("Edit server.json..."), page);
    auto *folder = new QPushButton(tr("Open folder"), page);
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    row->addWidget(edit);
    row->addWidget(folder);
    row->addStretch();
    gap(layout);
    layout->addRow(tr("File:"), row);
    connect(edit, &QPushButton::clicked, this, &ServerDialog::editFile);
    connect(folder, &QPushButton::clicked, this, []() {
        QDir().mkpath(Paths::serverData());
        QDesktopServices::openUrl(QUrl::fromLocalFile(Paths::serverData()));
    });
    return page;
}

void ServerDialog::load()
{
    const QJsonObject config = ServerConfigDialog::current();
    m_title->setText(config.value("title").toString());
    m_pictureFile = config.value("thumbnail").toString();
    m_newPicture = QImage();
    m_dropPicture = false;
    showPicture();
    m_public->setChecked(config.value("public").toBool(false));
    const QString accounts = config.value("accounts").toString("optional").toLower();
    m_accounts->setCurrentIndex(std::max(0, m_accounts->findData(accounts)));
    const QString joinMode = config.value("joinMode").toString("play").toLower();
    m_joinMode->setCurrentIndex(std::max(0, m_joinMode->findData(joinMode)));
    m_keep->setChecked(config.value("keepPlayChanges").toBool(false));
    m_mixed->setChecked(config.value("mixedClients").toBool(false));
    QStringList rules;
    for (const QJsonValue &rule : config.value("rules").toArray())
        if (rule.isString()) rules << rule.toString();
    m_rules->setPlainText(rules.join('\n'));
    for (const auto &[key, box] : m_switches)
        box->setChecked(config.value(key).toBool(true));
}

void ServerDialog::showPicture()
{
    QImage image = m_newPicture;
    if (image.isNull() && !m_dropPicture && !m_pictureFile.isEmpty()) {
        QImageReader reader(dataFile(m_pictureFile));
        reader.setAutoTransform(true);
        image = reader.read();
    }
    m_removePicture->setEnabled(!image.isNull());
    if (image.isNull()) {
        m_picture->setPixmap(QPixmap());
        m_picture->setText(tr("No picture"));
        return;
    }
    const QSize preview = PreviewSize * m_picture->devicePixelRatioF();
    const QImage scaled = image.scaled(preview, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QPixmap pixmap = QPixmap::fromImage(scaled.copy((scaled.width() - preview.width()) / 2, (scaled.height() - preview.height()) / 2,
        preview.width(), preview.height()));
    pixmap.setDevicePixelRatio(m_picture->devicePixelRatioF());
    m_picture->setPixmap(pixmap);
}

void ServerDialog::choosePicture()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Server picture"), QString(), tr("Images (*.png *.jpg *.jpeg *.webp *.bmp)"));
    if (path.isEmpty()) return;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull()) {
        m_status->setText(tr("Could not open this picture."));
        m_status->show();
        return;
    }
    if (image.width() > PictureSize.width() || image.height() > PictureSize.height())
        image = image.scaled(PictureSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    m_newPicture = image;
    m_dropPicture = false;
    m_status->hide();
    showPicture();
}

void ServerDialog::editFile()
{
    ServerConfigDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) return;
    m_fileEdited = true;
    load();
}

void ServerDialog::save()
{
    const QJsonObject before = ServerConfigDialog::current();
    QJsonObject config = before;
    const auto put = [&config](const QString &key, const QJsonValue &value, const QJsonValue &fallback) {
        if (value == fallback && !config.contains(key)) return;
        config.insert(key, value);
    };
    const QString title = m_title->text().trimmed();
    if (title.isEmpty()) config.remove("title");
    else config.insert("title", title);
    put("public", m_public->isChecked(), false);
    put("accounts", m_accounts->currentData().toString(), QStringLiteral("optional"));
    put("joinMode", m_joinMode->currentData().toString(), QStringLiteral("play"));
    put("keepPlayChanges", m_keep->isChecked(), false);
    put("mixedClients", m_mixed->isChecked(), false);
    QJsonArray rules;
    for (const QString &line : m_rules->toPlainText().split('\n')) {
        const QString rule = line.trimmed().left(MaxRule);
        if (!rule.isEmpty() && rules.size() < MaxRules) rules.append(rule);
    }
    if (rules.isEmpty()) config.remove("rules");
    else config.insert("rules", rules);
    for (const auto &[key, box] : m_switches)
        put(key, box->isChecked(), true);

    QDir().mkpath(Paths::serverData());
    bool pictureChanged = false;
    if (!m_newPicture.isNull()) {
        const QByteArray bytes = jpeg(m_newPicture);
        QSaveFile picture(dataFile(PictureName));
        if (bytes.isEmpty() || !picture.open(QIODevice::WriteOnly) || picture.write(bytes) < 0 || !picture.commit()) {
            m_status->setText(tr("Could not save the picture."));
            m_status->show();
            return;
        }
        config.insert("thumbnail", PictureName);
        pictureChanged = true;
    } else if (m_dropPicture) {
        config.remove("thumbnail");
    }

    if (config == before && !pictureChanged) {
        if (m_fileEdited) accept();
        else reject();
        return;
    }
    QSaveFile file(dataFile("server.json"));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(config).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        m_status->setText(tr("Could not save %1").arg(QDir::toNativeSeparators(dataFile("server.json"))));
        m_status->show();
        return;
    }
    accept();
}
