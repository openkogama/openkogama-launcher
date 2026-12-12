#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QDialog>
#include <QList>
#include <QPair>

class QComboBox;
class QDialogButtonBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

class EventEntryDialog : public QDialog
{
    Q_OBJECT

public:
    EventEntryDialog(const QString &title, const QDateTime &ends, QWidget *parent = nullptr);

private:
    void loadWorlds();
    void suggestName(const QString &name);
    void mapChosen(int index);
    void updatePicture();
    void choosePicture();
    void choosePlugins();
    void send();
    void exportWorld(int world);
    void collect(const QByteArray &map, const QByteArray &thumbnail);
    void upload();
    void fail(const QString &message);
    void setBusy(bool busy);
    int world() const;
    bool zipChosen() const;

    QNetworkAccessManager *m_net;
    QFormLayout *m_form;
    QComboBox *m_map;
    QLabel *m_zipHint;
    QLineEdit *m_name;
    QPlainTextEdit *m_about;
    QLineEdit *m_team;
    QLineEdit *m_built;
    QLineEdit *m_players;
    QLabel *m_picture;
    QLabel *m_plugins;
    QPushButton *m_pictureButton;
    QPushButton *m_pluginsButton;
    QProgressBar *m_progress;
    QDialogButtonBox *m_buttons;
    QPushButton *m_sendButton;
    QString m_mapFile;
    QString m_pictureFile;
    QString m_pluginsFile;
    QString m_suggestedName;
    QDateTime m_ends;
    QList<QPair<QString, QByteArray>> m_parts;
    qint64 m_total = 0;
    qint64 m_sent = 0;
    int m_lastMap = -1;
    bool m_zip = false;
};
