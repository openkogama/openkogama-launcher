#include "emotepicker.h"
#include "emotes.h"

#include <QApplication>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <utility>

namespace {

constexpr int Columns = 6;
constexpr int CellSize = 40;
constexpr int NameHeight = 24;

}

EmotePicker::EmotePicker(QWidget *parent)
    : QFrame(parent)
    , m_grid(new QGridLayout)
    , m_name(new QLabel)
{
    setObjectName("emotePicker");
    m_name->setObjectName("emoteName");
    m_name->setFixedHeight(NameHeight);
    m_name->setContentsMargins(6, 0, 6, 0);
    m_grid->setSpacing(0);
    m_grid->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    for (const QString &emote : Emotes::names()) {
        auto *button = new QToolButton(this);
        button->setIcon(Emotes::picture(emote, Emotes::Big, devicePixelRatioF()));
        button->setIconSize(QSize(Emotes::Big, Emotes::Big));
        button->setFixedSize(CellSize, CellSize);
        button->setFocusPolicy(Qt::NoFocus);
        button->setAccessibleName(emote);
        button->installEventFilter(this);
        button->hide();
        connect(button, &QToolButton::clicked, this, [this, emote]() {
            hide();
            emit chosen(emote);
        });
        m_buttons.append(button);
    }
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(7, 7, 7, 2);
    layout->setSpacing(0);
    layout->addLayout(m_grid);
    layout->addWidget(m_name);
    hide();
}

bool EmotePicker::open(const QString &filter)
{
    QStringList shown;
    for (const QString &emote : Emotes::names())
        if (emote.startsWith(filter)) shown.append(emote);
    if (filter.size() > 1)
        for (const QString &emote : Emotes::names())
            if (!emote.startsWith(filter) && emote.contains(filter)) shown.append(emote);
    if (shown.isEmpty()) {
        hide();
        return false;
    }
    if (shown != m_shown) {
        for (QToolButton *button : std::as_const(m_buttons)) {
            m_grid->removeWidget(button);
            button->hide();
            button->setProperty("current", false);
        }
        m_shown = shown;
        for (int i = 0; i < m_shown.size(); ++i) {
            m_grid->addWidget(buttonOf(i), i / Columns, i % Columns);
            buttonOf(i)->show();
        }
    }
    const int rows = (int(m_shown.size()) + Columns - 1) / Columns;
    const QMargins margins = layout()->contentsMargins();
    setFixedHeight(rows * CellSize + NameHeight + margins.top() + margins.bottom());
    select(0);
    show();
    raise();
    return true;
}

QToolButton *EmotePicker::buttonOf(int index) const
{
    return m_buttons.at(Emotes::names().indexOf(m_shown.at(index)));
}

void EmotePicker::select(int index)
{
    m_current = index;
    for (int i = 0; i < m_shown.size(); ++i) {
        QToolButton *button = buttonOf(i);
        button->setProperty("current", i == index);
        button->style()->unpolish(button);
        button->style()->polish(button);
    }
    m_name->setText(":" + m_shown.at(index) + ":");
}

void EmotePicker::step(int by)
{
    const int count = int(m_shown.size());
    select((m_current + by + count) % count);
}

void EmotePicker::stepRow(int by)
{
    const int next = m_current + by * Columns;
    if (next >= 0 && next < m_shown.size()) select(next);
}

void EmotePicker::choose()
{
    const QString emote = m_shown.at(m_current);
    hide();
    emit chosen(emote);
}

bool EmotePicker::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Enter && watched->parent() == this) {
        const int index = int(m_shown.indexOf(static_cast<QWidget *>(watched)->accessibleName()));
        if (index >= 0) select(index);
    }
    if (event->type() == QEvent::MouseButtonPress && watched->isWidgetType() && isVisible()) {
        const auto *pressed = static_cast<QWidget *>(watched);
        if (pressed != this && !isAncestorOf(pressed) && !pressed->property("opensEmotes").toBool()) hide();
    }
    return QFrame::eventFilter(watched, event);
}

void EmotePicker::showEvent(QShowEvent *event)
{
    QFrame::showEvent(event);
    qApp->installEventFilter(this);
}

void EmotePicker::hideEvent(QHideEvent *event)
{
    qApp->removeEventFilter(this);
    QFrame::hideEvent(event);
}
