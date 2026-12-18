#pragma once

#include <QFrame>
#include <QStringList>

class QGridLayout;
class QLabel;
class QToolButton;

class EmotePicker : public QFrame
{
    Q_OBJECT

public:
    explicit EmotePicker(QWidget *parent);
    bool open(const QString &filter);
    void step(int by);
    void stepRow(int by);
    void choose();

signals:
    void chosen(const QString &emote);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QToolButton *buttonOf(int index) const;
    void select(int index);

    QGridLayout *m_grid;
    QLabel *m_name;
    QList<QToolButton *> m_buttons;
    QStringList m_shown;
    int m_current = 0;
};
