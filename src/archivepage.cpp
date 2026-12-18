#include "archivepage.h"
#include "archivebrowser.h"
#include "theme.h"

#include <QEvent>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>

ArchivePage::ArchivePage(QWidget *parent)
    : QWidget(parent)
    , m_kinds(new QTabBar(this))
    , m_stack(new QStackedWidget(this))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 8, 0, 0);
    layout->setSpacing(8);
    m_kinds->setObjectName("archiveKinds");
    m_kinds->setDrawBase(false);
    m_kinds->setExpanding(false);
    layout->addWidget(m_kinds);
    layout->addWidget(m_stack, 1);

    for (const ArchiveBrowser::Kind kind : {ArchiveBrowser::Maps, ArchiveBrowser::Avatars, ArchiveBrowser::Models, ArchiveBrowser::Items}) {
        auto *browser = new ArchiveBrowser(kind, m_stack);
        m_stack->addWidget(browser);
        m_kinds->addTab(QString());
        connect(browser, &ArchiveBrowser::importRequested, this, &ArchivePage::importRequested);
        connect(browser, &ArchiveBrowser::shareRequested, this, &ArchivePage::shareRequested);
        connect(browser, &ArchiveBrowser::clientForYearRequested, this, &ArchivePage::clientForYearRequested);
    }
    retranslate();

    Theme::decorate(m_kinds, {"gamepad", "user", "cube", "sword"}, false);

    connect(m_kinds, &QTabBar::currentChanged, this, [this](int index) {
        m_stack->setCurrentIndex(index);
        if (isVisible()) load();
    });
}

void ArchivePage::retranslate()
{
    const QStringList labels = {tr("Maps"), tr("Avatars"), tr("Models"), tr("Items")};
    const QStringList tips = {tr("Browse and download archived KoGaMa maps"), tr("Browse and download archived KoGaMa avatars"),
        tr("Browse and download archived KoGaMa models"), tr("Browse and download archived KoGaMa items")};
    for (int i = 0; i < m_kinds->count(); ++i) {
        m_kinds->setTabText(i, labels.value(i));
        m_kinds->setTabToolTip(i, tips.value(i));
    }
}

void ArchivePage::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) retranslate();
}

void ArchivePage::load()
{
    if (auto *browser = qobject_cast<ArchiveBrowser *>(m_stack->currentWidget()))
        browser->ensureLoaded();
}
