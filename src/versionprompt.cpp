#include "versionprompt.h"

#include <QEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

VersionPrompt::VersionPrompt(Kind kind, QWidget *parent)
    : QWidget(parent)
    , m_kind(kind)
    , m_title(new QLabel(this))
    , m_text(new QLabel(this))
    , m_open(new QPushButton(this))
    , m_add(new QPushButton(this))
{
    setObjectName("versionPrompt");
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(8);
    layout->addStretch(1);
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    for (QLabel *label : {m_title, m_text}) {
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        layout->addWidget(label);
    }
    for (QPushButton *button : {m_open, m_add}) {
        button->setProperty("primary", true);
        button->setMinimumWidth(200);
        layout->addWidget(button, 0, Qt::AlignHCenter);
    }
    layout->addStretch(1);
    connect(m_open, &QPushButton::clicked, this, &VersionPrompt::openRequested);
    connect(m_add, &QPushButton::clicked, this, &VersionPrompt::addRequested);
    setInstalled(false);
}

void VersionPrompt::setInstalled(bool installed)
{
    m_installed = installed;
    m_open->setVisible(installed);
    m_add->setVisible(!installed);
    retranslate();
}

void VersionPrompt::retranslate()
{
    const bool avatars = m_kind == Avatars;
    m_title->setText(avatars ? tr("Your avatars") : tr("Your inventory"));
    if (m_installed)
        m_text->setText(avatars ? tr("They are saved in your game version. Open it to see them.")
            : tr("Your models and items are saved in your game version. Open it to see them."));
    else
        m_text->setText(avatars ? tr("Add a game version first, then your avatars show up here.")
            : tr("Add a game version first, then your models and items show up here."));
    m_open->setText(tr("Open game version"));
    m_add->setText(tr("Add my first version..."));
}

void VersionPrompt::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) retranslate();
}
