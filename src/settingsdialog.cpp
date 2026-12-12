#include "settingsdialog.h"
#include "ui_settingsdialog.h"
#include "settings.h"
#include "discordpresence.h"
#include "clientpatches.h"
#include "account.h"
#include "gameruntime.h"
#include "languages.h"
#include "theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::SettingsDialog)
{
    ui->setupUi(this);
    auto *account = new QWidget(ui->generalPage);
    auto *accountRow = new QHBoxLayout(account);
    accountRow->setContentsMargins(0, 0, 0, 0);
    m_account = new QLabel(account);
    m_accountButton = new QPushButton(account);
    accountRow->addWidget(m_account, 1);
    accountRow->addWidget(m_accountButton);
    ui->generalLayout->insertRow(0, tr("Account:"), account);
    connect(m_accountButton, &QPushButton::clicked, this, &SettingsDialog::switchAccount);
    connect(Account::events(), &AccountEvents::changed, this, &SettingsDialog::showAccount);
    showAccount();
    m_language = new QComboBox(ui->generalPage);
    m_language->addItem(tr("System"), QString());
    for (const QString &code : Languages::available())
        m_language->addItem(Languages::nameOf(code), code);
    m_language->setCurrentIndex(qMax(0, m_language->findData(Settings::language())));
    ui->generalLayout->addRow(tr("Language:"), m_language);
    m_style = new QComboBox(ui->generalPage);
    const QHash<QString, QString> styleNames = {{"retro", tr("Retro")}, {"classic", tr("Classic")}, {"plain", tr("Plain")}};
    for (const QString &style : Theme::styles())
        m_style->addItem(styleNames.value(style, style), style);
    m_style->setCurrentIndex(qMax(0, m_style->findData(Theme::style())));
    ui->generalLayout->addRow(tr("Style:"), m_style);
    m_theme = new QComboBox(ui->generalPage);
    m_theme->addItem(tr("System"), QString());
    m_theme->addItem(tr("Light"), "light");
    m_theme->addItem(tr("Dark"), "dark");
    m_theme->setCurrentIndex(qMax(0, m_theme->findData(Settings::theme())));
    ui->generalLayout->addRow(tr("Theme:"), m_theme);
    const auto lockTheme = [this]() { m_theme->setEnabled(!Theme::alwaysDark(m_style->currentData().toString())); };
    connect(m_style, &QComboBox::currentIndexChanged, this, lockTheme);
    lockTheme();
#ifndef Q_OS_WIN
    auto *protonRowWidget = new QWidget(ui->generalPage);
    auto *protonRow = new QHBoxLayout(protonRowWidget);
    protonRow->setContentsMargins(0, 0, 0, 0);
    m_proton = new QComboBox(protonRowWidget);
    m_installProtonButton = new QPushButton(tr("Install latest..."), protonRowWidget);
    protonRow->addWidget(m_proton, 1);
    protonRow->addWidget(m_installProtonButton);
    ui->generalLayout->addRow(tr("Runtime:"), protonRowWidget);
    refreshProtons(Settings::protonPath());
    connect(m_installProtonButton, &QPushButton::clicked, this, [this]() {
        QString installed;
        if (GameRuntime::installProton(this, &installed))
            refreshProtons(installed);
    });
#endif
    m_askMapClient = new QCheckBox(tr("Ask to download a matching KoGaMa client when adding archived maps"), ui->generalPage);
    m_askMapClient->setChecked(Settings::askMapClientVersion());
    ui->generalLayout->addRow(QString(), m_askMapClient);
    ui->nicknameEdit->setText(Settings::nickname());
    ui->consoleOnLaunchCheck->setChecked(Settings::consoleOnLaunch());
    ui->consoleOnCrashCheck->setChecked(Settings::consoleOnCrash());
    ui->discordPresenceCheck->setChecked(Settings::discordPresence());
    for (const ClientPatch &patch : ClientPatches::all()) {
        auto *check = new QCheckBox(patch.name, ui->clientPatchesPage);
        check->setToolTip(patch.description);
        check->setChecked(Settings::clientPatch(patch.id));
        ui->clientPatchesLayout->addWidget(check);
        m_patches.append({patch.id, check});
    }
    ui->clientPatchesLayout->addStretch();
    adjustSize();
}

SettingsDialog::~SettingsDialog()
{
    delete ui;
}

void SettingsDialog::showAccount()
{
    const QString name = Account::name();
    m_account->setText(name.isEmpty() ? tr("Not signed in") : name);
    m_accountButton->setText(name.isEmpty() ? tr("Sign in...") : tr("Sign out"));
}

void SettingsDialog::switchAccount()
{
    if (!Account::name().isEmpty()) {
        Account::signOut();
        return;
    }
    QDesktopServices::openUrl(Account::signInPage());
    m_account->setText(tr("Finish in your browser"));
}

#ifndef Q_OS_WIN
void SettingsDialog::refreshProtons(const QString &selectPath)
{
    m_proton->clear();
    m_proton->addItem(tr("Automatic (newest GE-Proton)"), QString());
    if (GameRuntime::systemWineFound() || selectPath == "wine")
        m_proton->addItem(tr("System Wine"), QStringLiteral("wine"));
    for (const GameRuntime::ProtonBuild &build : GameRuntime::installedProtons())
        m_proton->addItem(build.name, build.path);
    const int idx = m_proton->findData(selectPath);
    m_proton->setCurrentIndex(idx >= 0 ? idx : 0);
}
#endif

void SettingsDialog::accept()
{
    Settings::setNickname(ui->nicknameEdit->text().trimmed());
    Settings::setConsoleOnLaunch(ui->consoleOnLaunchCheck->isChecked());
    Settings::setConsoleOnCrash(ui->consoleOnCrashCheck->isChecked());
    Settings::setDiscordPresence(ui->discordPresenceCheck->isChecked());
#ifndef Q_OS_WIN
    if (m_proton)
        Settings::setProtonPath(m_proton->currentData().toString());
#endif
    Settings::setAskMapClientVersion(m_askMapClient->isChecked());
    for (const auto &[id, check] : m_patches)
        Settings::setClientPatch(id, check->isChecked());
    const QString language = m_language->currentData().toString();
    if (language != Settings::language()) {
        Settings::setLanguage(language);
        Languages::reload();
    }
    const QString style = m_style->currentData().toString();
    const QString theme = m_theme->currentData().toString();
    if (style != Theme::style() || theme != Settings::theme()) {
        Settings::setStyle(style);
        Settings::setTheme(theme);
        Theme::use(style, theme);
    }
    DiscordPresence::refresh();
    QDialog::accept();
}
