#pragma once

#include <QDialog>
#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QPair>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

class ServerDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ServerDialog(QWidget *parent = nullptr);

private:
    QWidget *generalPage();
    QWidget *advancedPage();
    void load();
    void showPicture();
    void choosePicture();
    void editFile();
    void save();

    QLineEdit *m_title;
    QLabel *m_picture;
    QPushButton *m_removePicture;
    QCheckBox *m_public;
    QComboBox *m_accounts;
    QComboBox *m_joinMode;
    QCheckBox *m_keep;
    QCheckBox *m_mixed;
    QPlainTextEdit *m_rules;
    QList<QPair<QString, QCheckBox *>> m_switches;
    QLabel *m_status;
    QImage m_newPicture;
    QString m_pictureFile;
    bool m_dropPicture = false;
    bool m_fileEdited = false;
};
