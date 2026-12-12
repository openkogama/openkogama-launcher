#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

class VersionPrompt : public QWidget
{
    Q_OBJECT

public:
    enum Kind { Avatars, Inventory };

    explicit VersionPrompt(Kind kind, QWidget *parent = nullptr);

    void setInstalled(bool installed);

signals:
    void openRequested();
    void addRequested();

protected:
    void changeEvent(QEvent *event) override;

private:
    void retranslate();

    Kind m_kind;
    QLabel *m_title;
    QLabel *m_text;
    QPushButton *m_open;
    QPushButton *m_add;
    bool m_installed = false;
};
