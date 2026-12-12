#include "eventpage.h"
#include "account.h"
#include "evententrydialog.h"
#include "languages.h"
#include "settings.h"

#include <QDesktopServices>
#include <QEvent>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScrollArea>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>

namespace {

constexpr qint64 MaxEvent = 64 * 1024;
constexpr int Timeout = 8000;
constexpr int Found = 200;
constexpr int Missing = 404;
constexpr qint64 Day = 24 * 60 * 60;
constexpr int ColumnWidth = 660;
constexpr int SectionGap = 10;

QUrl safeLink(const QString &text)
{
    const QUrl url(text.trimmed());
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() ? url : QUrl();
}

QString article(const QString &markdown, const QFont &font)
{
    QTextDocument document;
    document.setDefaultFont(font);
    document.setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() == 0) continue;
        QTextCursor cursor(block);
        QTextBlockFormat paragraph = block.blockFormat();
        paragraph.setHeadingLevel(0);
        paragraph.setTopMargin(SectionGap);
        paragraph.setBottomMargin(0);
        cursor.setBlockFormat(paragraph);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        QTextCharFormat heading;
        heading.setProperty(QTextFormat::FontSizeAdjustment, 0);
        heading.setFontWeight(QFont::Bold);
        cursor.mergeCharFormat(heading);
    }
    return document.toHtml();
}

QString friendlyTime(const QDateTime &time)
{
    QLocale locale(Languages::current());
    if (!Languages::available().contains(QLocale::languageToCode(locale.language()))) locale = QLocale(QLocale::English);
    return locale.toString(time.toLocalTime(), "d MMMM HH:mm");
}

}

EventPage::EventPage(QWidget *parent)
    : QWidget(parent)
    , m_net(new QNetworkAccessManager(this))
    , m_title(new QLabel)
    , m_deadline(new QLabel)
    , m_text(new QLabel)
    , m_send(new QPushButton)
    , m_thread(new QPushButton)
{
    m_title->setObjectName("eventTitle");
    m_title->setTextFormat(Qt::PlainText);
    m_title->setWordWrap(true);
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_deadline->setObjectName("eventDeadline");
    m_deadline->setTextFormat(Qt::PlainText);
    m_text->setObjectName("eventText");
    m_text->setTextFormat(Qt::RichText);
    m_text->setWordWrap(true);
    m_text->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_text->setTextInteractionFlags(Qt::TextBrowserInteraction);
    m_text->setOpenExternalLinks(false);
    connect(m_text, &QLabel::linkActivated, this, [](const QString &link) {
        if (const QUrl url = safeLink(link); url.isValid()) QDesktopServices::openUrl(url);
    });

    m_send->setProperty("primary", true);
    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 4, 0, 4);
    buttons->addWidget(m_send);
    buttons->addWidget(m_thread);
    buttons->addStretch();

    auto *column = new QWidget;
    column->setMaximumWidth(ColumnWidth);
    auto *columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(4);
    columnLayout->addWidget(m_title);
    columnLayout->addWidget(m_deadline);
    columnLayout->addLayout(buttons);
    columnLayout->addWidget(m_text);
    columnLayout->addStretch();

    auto *content = new QWidget;
    auto *contentLayout = new QHBoxLayout(content);
    contentLayout->setContentsMargins(0, 8, 0, 8);
    contentLayout->addWidget(column, 1);
    contentLayout->addStretch();

    auto *scroll = new QScrollArea(this);
    scroll->setObjectName("eventScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(content);
    content->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll);

    connect(m_send, &QPushButton::clicked, this, &EventPage::sendEntry);
    connect(m_thread, &QPushButton::clicked, this, [this]() {
        const QUrl link = safeLink(m_event.value("link").toString());
        if (link.isValid()) QDesktopServices::openUrl(link);
    });
    m_thread->hide();
    retranslate();
}

void EventPage::load()
{
    QNetworkRequest request{QUrl(Settings::eventUrl())};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(Timeout);
    QNetworkReply *reply = m_net->get(request);
    auto data = std::make_shared<QByteArray>();
    connect(reply, &QNetworkReply::readyRead, this, [reply, data]() {
        *data += reply->read(MaxEvent + 1 - data->size());
        if (data->size() > MaxEvent) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, data]() {
        reply->deleteLater();
        *data += reply->read(MaxEvent + 1 - data->size());
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == Missing) {
            present({});
            return;
        }
        const QJsonObject event = QJsonDocument::fromJson(*data).object();
        if (status != Found || reply->error() != QNetworkReply::NoError || data->size() > MaxEvent) return;
        present(event.value("title").toString().trimmed().isEmpty() ? QJsonObject() : event);
    });
}

void EventPage::present(const QJsonObject &event)
{
    m_event = event;
    m_ends = QDateTime::fromString(event.value("ends").toString(), Qt::ISODate);
    m_title->setText(event.value("title").toString().trimmed());
    m_text->setText(article(event.value("text").toString().trimmed(), m_text->font()));
    m_thread->setVisible(safeLink(event.value("link").toString()).isValid());
    updateDeadline();
    const bool available = !event.isEmpty();
    if (available == m_available) return;
    m_available = available;
    emit availableChanged(available);
}

bool EventPage::open() const
{
    if (m_event.isEmpty() || !m_event.value("open").toBool(true)) return false;
    return !m_ends.isValid() || QDateTime::currentDateTimeUtc() < m_ends;
}

void EventPage::updateDeadline()
{
    m_send->setEnabled(open());
    m_deadline->setVisible(m_ends.isValid());
    if (!m_ends.isValid()) return;
    const QString when = friendlyTime(m_ends);
    if (!open()) {
        m_deadline->setText(tr("Entries closed %1").arg(when));
        return;
    }
    const int days = int(QDateTime::currentDateTimeUtc().secsTo(m_ends) / Day);
    m_deadline->setText(days > 0 ? tr("%n day(s) left, entries close %1", nullptr, days).arg(when)
                                 : tr("Less than a day left, entries close %1").arg(when));
}

void EventPage::sendEntry()
{
    if (!open()) return;
    if (Account::name().isEmpty()) {
        QMessageBox box(QMessageBox::Information, tr("Sign in to send a map"),
            tr("Sending a map needs an OpenKogama account, so we know whose map it is.\n\n"
               "Sign in or create a free account in your browser, then press Send your map again."),
            QMessageBox::Cancel, this);
        box.setTextFormat(Qt::PlainText);
        QPushButton *signIn = box.addButton(tr("Sign in"), QMessageBox::AcceptRole);
        signIn->setProperty("primary", true);
        box.setDefaultButton(signIn);
        box.exec();
        if (box.clickedButton() == signIn) QDesktopServices::openUrl(Account::signInPage());
        return;
    }
    EventEntryDialog dialog(m_title->text(), m_ends, this);
    dialog.exec();
}

void EventPage::retranslate()
{
    m_send->setText(tr("Send your map..."));
    m_thread->setText(tr("Open the thread"));
    updateDeadline();
}

void EventPage::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) retranslate();
}

void EventPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    updateDeadline();
    load();
}
