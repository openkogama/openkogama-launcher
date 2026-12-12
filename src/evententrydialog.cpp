#include "evententrydialog.h"
#include "account.h"
#include "dialogs.h"
#include "paths.h"

#include <QBuffer>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <utility>

namespace {

constexpr qint64 MaxMap = 50LL * 1024 * 1024;
constexpr qint64 MaxZip = 100LL * 1024 * 1024;
constexpr qint64 MaxPlugins = 50LL * 1024 * 1024;
constexpr int MaxPictureWidth = 1280;
constexpr int MaxName = 100;
constexpr int MaxShort = 100;
constexpr int MaxPlayers = 20;
constexpr int MaxAbout = 1000;
constexpr int Steps = 1000;
constexpr int LocalTimeout = 15000;
constexpr int UploadTimeout = 60000;
constexpr int Ok = 200;
constexpr int Unauthorized = 401;
constexpr int ChooseFile = -1;
constexpr int ChosenFile = -2;
constexpr int ChooseZip = -3;
constexpr int PictureRow = 7;
constexpr int PluginsRow = 8;

QByteArray readFile(const QString &path, qint64 limit)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit) return {};
    return file.readAll();
}

QByteArray jpeg(const QImage &image)
{
    if (image.isNull()) return {};
    const QImage scaled = image.width() > MaxPictureWidth ? image.scaledToWidth(MaxPictureWidth, Qt::SmoothTransformation) : image;
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !scaled.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPG", 90)) return {};
    return bytes;
}

}

EventEntryDialog::EventEntryDialog(const QString &title, const QDateTime &ends, QWidget *parent)
    : QDialog(parent)
    , m_net(new QNetworkAccessManager(this))
    , m_form(new QFormLayout)
    , m_map(new QComboBox(this))
    , m_zipHint(new QLabel(this))
    , m_name(new QLineEdit(this))
    , m_about(new QPlainTextEdit(this))
    , m_team(new QLineEdit(this))
    , m_built(new QLineEdit(this))
    , m_players(new QLineEdit(this))
    , m_picture(new QLabel(this))
    , m_plugins(new QLabel(this))
    , m_pictureButton(new QPushButton(tr("Choose..."), this))
    , m_pluginsButton(new QPushButton(tr("Choose..."), this))
    , m_progress(new QProgressBar(this))
    , m_buttons(new QDialogButtonBox(QDialogButtonBox::Cancel, this))
    , m_sendButton(m_buttons->addButton(tr("Send"), QDialogButtonBox::AcceptRole))
    , m_ends(ends)
{
    setWindowTitle(tr("Send your map to %1").arg(title));
    m_name->setMaxLength(MaxName);
    m_team->setMaxLength(MaxShort);
    m_built->setMaxLength(MaxShort);
    m_players->setMaxLength(MaxPlayers);
    m_about->setPlaceholderText(tr("A few words about the map"));
    m_team->setPlaceholderText(tr("OpenKogama names of your teammates, if any"));
    m_built->setPlaceholderText(tr("For example OpenKogama 2018, Regama or KoGaMap"));
    m_players->setPlaceholderText(tr("For example 1-8"));
    m_about->setTabChangesFocus(true);
    m_about->setFixedHeight(m_about->fontMetrics().lineSpacing() * 4 + 2 * m_about->frameWidth() + 8);
    m_picture->setTextFormat(Qt::PlainText);
    m_plugins->setTextFormat(Qt::PlainText);
    m_plugins->setText(tr("None"));

    auto row = [](QPushButton *button, QLabel *label) {
        auto *layout = new QHBoxLayout;
        layout->addWidget(button);
        layout->addWidget(label, 1);
        return layout;
    };
    m_zipHint->setText(tr("The zip goes as it is, so put all the worlds, plugins, scripts and pictures in it."));
    m_zipHint->setTextFormat(Qt::PlainText);
    m_zipHint->setWordWrap(true);
    m_form->addRow(tr("Map:"), m_map);
    m_form->addRow(QString(), m_zipHint);
    m_form->addRow(tr("Name:"), m_name);
    m_form->addRow(tr("Description:"), m_about);
    m_form->addRow(tr("Team:"), m_team);
    m_form->addRow(tr("Built on:"), m_built);
    m_form->addRow(tr("Players:"), m_players);
    m_form->addRow(tr("Picture:"), row(m_pictureButton, m_picture));
    m_form->addRow(tr("Plugins and scripts:"), row(m_pluginsButton, m_plugins));
    m_form->setRowVisible(m_zipHint, false);

    auto *note = new QLabel(tr("Sending again replaces your entry until the contest ends. "
                               "Send only your own work, following the rules and the terms of use."), this);
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);

    m_progress->setRange(0, Steps);
    m_progress->setTextVisible(false);
    m_progress->hide();
    m_sendButton->setProperty("primary", true);
    m_sendButton->setDefault(true);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(m_form);
    layout->addWidget(note);
    layout->addWidget(m_progress);
    layout->addWidget(m_buttons);

    m_map->addItem(tr("Map file..."), ChooseFile);
    m_map->addItem(tr("Zip with several worlds or plugins..."), ChooseZip);
    connect(m_map, &QComboBox::activated, this, &EventEntryDialog::mapChosen);
    connect(m_name, &QLineEdit::textEdited, this, [this]() { m_suggestedName.clear(); });
    connect(m_pictureButton, &QPushButton::clicked, this, &EventEntryDialog::choosePicture);
    connect(m_pluginsButton, &QPushButton::clicked, this, &EventEntryDialog::choosePlugins);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &EventEntryDialog::send);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    updatePicture();
    resize(520, sizeHint().height());
    loadWorlds();
}

int EventEntryDialog::world() const
{
    const int id = m_map->currentData().toInt();
    return id > 0 ? id : 0;
}

bool EventEntryDialog::zipChosen() const
{
    return m_zip && m_map->currentData().toInt() == ChosenFile;
}

void EventEntryDialog::loadWorlds()
{
    QNetworkRequest request(QUrl(LocalServerUrl + "/api/worlds"));
    request.setTransferTimeout(LocalTimeout);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) return;
        int at = 0;
        for (const QJsonValue &value : QJsonDocument::fromJson(reply->readAll()).array()) {
            const QJsonObject world = value.toObject();
            const int id = world.value("id").toInt();
            const QString name = world.value("name").toString().trimmed();
            if (id > 0 && !name.isEmpty()) m_map->insertItem(at++, name, id);
        }
        if (at == 0 || !m_mapFile.isEmpty()) return;
        m_map->setCurrentIndex(0);
        mapChosen(0);
    });
}

void EventEntryDialog::suggestName(const QString &name)
{
    if (!m_name->text().trimmed().isEmpty() && m_name->text() != m_suggestedName) return;
    m_suggestedName = name.left(MaxName);
    m_name->setText(m_suggestedName);
}

void EventEntryDialog::mapChosen(int index)
{
    const int choice = m_map->itemData(index).toInt();
    if (choice == ChooseFile || choice == ChooseZip) {
        const QString path = choice == ChooseZip
            ? QFileDialog::getOpenFileName(this, tr("Choose your zip"), QString(), tr("Zip archives (*.zip)"))
            : QFileDialog::getOpenFileName(this, tr("Choose your map"), QString(), tr("Maps (*.kgmap *.kgm);;All files (*)"));
        if (path.isEmpty()) {
            m_map->setCurrentIndex(qMax(0, m_map->findData(m_lastMap)));
            return;
        }
        m_mapFile = path;
        m_zip = choice == ChooseZip || path.endsWith(".zip", Qt::CaseInsensitive);
        int file = m_map->findData(ChosenFile);
        if (file < 0) {
            file = m_map->findData(ChooseFile);
            m_map->insertItem(file, QString(), ChosenFile);
        }
        m_map->setItemText(file, QFileInfo(path).fileName());
        m_map->setCurrentIndex(file);
        suggestName(QFileInfo(path).completeBaseName());
    } else if (world() > 0) {
        suggestName(m_map->currentText());
    }
    m_lastMap = m_map->currentData().toInt();
    updatePicture();
    const bool zip = zipChosen();
    m_form->setRowVisible(m_zipHint, zip);
    m_form->setRowVisible(PictureRow, !zip);
    m_form->setRowVisible(PluginsRow, !zip);
    layout()->activate();
    if (const int height = heightForWidth(width()); height > 0) resize(width(), height);
}

void EventEntryDialog::updatePicture()
{
    if (!m_pictureFile.isEmpty()) m_picture->setText(QFileInfo(m_pictureFile).fileName());
    else m_picture->setText(world() > 0 ? tr("The world's picture") : tr("None"));
}

void EventEntryDialog::choosePicture()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Choose a picture"), QString(),
        tr("Pictures (*.png *.jpg *.jpeg *.bmp *.webp);;All files (*)"));
    if (path.isEmpty()) return;
    if (QImage(path).isNull()) {
        Dialogs::warning(this, windowTitle(), tr("Could not open this picture."));
        return;
    }
    m_pictureFile = path;
    updatePicture();
}

void EventEntryDialog::choosePlugins()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Choose plugins and scripts"), QString(), tr("Zip archives (*.zip)"));
    if (path.isEmpty()) return;
    m_pluginsFile = path;
    m_plugins->setText(QFileInfo(path).fileName());
}

void EventEntryDialog::send()
{
    if (m_ends.isValid() && QDateTime::currentDateTimeUtc() >= m_ends) {
        fail(tr("The contest no longer takes entries."));
        return;
    }
    if (Account::name().isEmpty()) {
        fail(tr("Sign in to your OpenKogama account first."));
        return;
    }
    if (m_name->text().trimmed().isEmpty()) {
        fail(tr("Give your map a name."));
        m_name->setFocus();
        return;
    }
    if (world() == 0 && m_mapFile.isEmpty()) {
        fail(tr("Choose one of your worlds or a map file."));
        return;
    }
    setBusy(true);
    if (const int id = world()) {
        exportWorld(id);
        return;
    }
    const bool zip = zipChosen();
    const QByteArray map = readFile(m_mapFile, zip ? MaxZip : MaxMap);
    if (map.isEmpty()) {
        fail(zip ? tr("Could not read this zip, or it is bigger than 100 MB.") : tr("Could not read this map, or it is bigger than 50 MB."));
        return;
    }
    if (zip && !map.startsWith("PK\x03\x04")) {
        fail(tr("This file is not a zip archive."));
        return;
    }
    collect(map, {});
}

void EventEntryDialog::exportWorld(int id)
{
    QUrl url(LocalServerUrl + "/api/worlds/export");
    url.setQuery(QUrlQuery{{"id", QString::number(id)}});
    QNetworkRequest request(url);
    request.setTransferTimeout(LocalTimeout);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id]() {
        reply->deleteLater();
        const QByteArray map = reply->readAll();
        if (reply->error() != QNetworkReply::NoError || map.isEmpty()) {
            fail(tr("Could not export this world."));
            return;
        }
        if (map.size() > MaxMap) {
            fail(tr("This world is bigger than 50 MB."));
            return;
        }
        if (!m_pictureFile.isEmpty()) {
            collect(map, {});
            return;
        }
        QNetworkRequest thumbnail(QUrl(LocalServerUrl + "/api/worlds/thumbnail?id=" + QString::number(id)));
        thumbnail.setTransferTimeout(LocalTimeout);
        QNetworkReply *picture = m_net->get(thumbnail);
        connect(picture, &QNetworkReply::finished, this, [this, picture, map]() {
            picture->deleteLater();
            collect(map, picture->error() == QNetworkReply::NoError ? picture->readAll() : QByteArray());
        });
    });
}

void EventEntryDialog::collect(const QByteArray &map, const QByteArray &thumbnail)
{
    const bool zip = zipChosen();
    const QByteArray picture = zip ? QByteArray() : jpeg(m_pictureFile.isEmpty() ? QImage::fromData(thumbnail) : QImage(m_pictureFile));
    QByteArray plugins;
    if (!zip && !m_pluginsFile.isEmpty()) {
        plugins = readFile(m_pluginsFile, MaxPlugins);
        if (!plugins.startsWith("PK\x03\x04")) {
            fail(tr("Plugins and scripts go in one zip file of up to 50 MB."));
            return;
        }
    }
    const QJsonObject info{
        {"name", m_name->text().trimmed()},
        {"about", m_about->toPlainText().trimmed().left(MaxAbout)},
        {"team", m_team->text().trimmed()},
        {"built", m_built->text().trimmed()},
        {"players", m_players->text().trimmed()},
    };
    m_parts = {{"map", map}};
    if (!picture.isEmpty()) m_parts.append({"picture", picture});
    if (!plugins.isEmpty()) m_parts.append({"plugins", plugins});
    m_parts.append({"info", QJsonDocument(info).toJson(QJsonDocument::Compact)});
    m_total = 0;
    for (const auto &part : std::as_const(m_parts)) m_total += part.second.size();
    m_sent = 0;
    upload();
}

void EventEntryDialog::upload()
{
    if (m_parts.isEmpty()) {
        setBusy(false);
        Dialogs::information(this, windowTitle(), m_ends.isValid()
            ? tr("Your map is in. You can send it again until %1 to replace it.").arg(m_ends.toLocalTime().toString("yyyy-MM-dd HH:mm"))
            : tr("Your map is in."));
        accept();
        return;
    }
    const QPair<QString, QByteArray> part = m_parts.takeFirst();
    QNetworkRequest request = Account::request("/event/entry?part=" + part.first);
    request.setHeader(QNetworkRequest::ContentTypeHeader, part.first == "info" ? "application/json" : "application/octet-stream");
    request.setTransferTimeout(UploadTimeout);
    QNetworkReply *reply = m_net->post(request, part.second);
    const qint64 before = m_sent;
    const qint64 size = part.second.size();
    connect(reply, &QNetworkReply::uploadProgress, this, [this, before](qint64 sent, qint64) {
        m_progress->setValue(int((before + sent) * Steps / qMax<qint64>(1, m_total)));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, size]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == Ok) {
            m_sent += size;
            upload();
            return;
        }
        if (status == Unauthorized) {
            Account::expired();
            fail(tr("Your sign-in has expired. Sign in again and send the map once more."));
            return;
        }
        fail(Account::Reply{status, QJsonDocument::fromJson(reply->readAll()).object()}.error());
    });
}

void EventEntryDialog::fail(const QString &message)
{
    m_parts.clear();
    setBusy(false);
    Dialogs::warning(this, windowTitle(), message);
}

void EventEntryDialog::setBusy(bool busy)
{
    const QList<QWidget *> form{m_map, m_name, m_about, m_team, m_built, m_players, m_pictureButton, m_pluginsButton, m_sendButton};
    for (QWidget *widget : form) widget->setEnabled(!busy);
    m_progress->setValue(0);
    m_progress->setVisible(busy);
}
