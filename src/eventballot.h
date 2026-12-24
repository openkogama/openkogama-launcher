#pragma once

#include "eventgame.h"
#include "links.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPixmap>
#include <QTimer>
#include <QWidget>

class QBoxLayout;
class QFrame;
class QLabel;
class QNetworkAccessManager;
class QPushButton;
class QVBoxLayout;

class EventBallot : public QWidget
{
    Q_OBJECT

public:
    explicit EventBallot(QWidget *parent = nullptr);
    void load();
    void setOpen(bool open);
    void setTheme(const QString &theme);
    void follow(EventGame *game);

signals:
    void importRequested(const ImportRequest &request, const QUrl &thumbnailUrl);
    void playRequested(const EventMap &map);
    void signInNeeded();

protected:
    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Side
    {
        int id = 0;
        bool played = false;
        int here = 0;
        QFrame *frame = nullptr;
        QLabel *picture = nullptr;
        QLabel *name = nullptr;
        QLabel *note = nullptr;
        QLabel *about = nullptr;
        QPushButton *more = nullptr;
        QPushButton *play = nullptr;
        QPushButton *choose = nullptr;
    };

    struct Place
    {
        int id = 0;
        QLabel *picture = nullptr;
        QLabel *by = nullptr;
        QLabel *score = nullptr;
        QPushButton *add = nullptr;
    };

    Side addSide();
    QJsonObject mapOf(int id) const;
    void loadMaps();
    void loadPair();
    void loadPicture(int id);
    void send(const QString &path, bool answer);
    void present(const QByteArray &reply);
    void presentRanking();
    void play(int id);
    void arrange();
    void drawPicture(QLabel *label, int id, const QSize &size);
    void updateTexts();

    QNetworkAccessManager *m_net;
    QLabel *m_theme;
    QLabel *m_intro;
    QLabel *m_note;
    QPushButton *m_begin;
    QWidget *m_pair;
    QBoxLayout *m_sides;
    QLabel *m_count;
    QPushButton *m_skip;
    QVBoxLayout *m_ranking;
    QList<Side> m_side;
    QList<Place> m_places;
    QHash<int, QPixmap> m_pictures;
    QJsonArray m_maps;
    QString m_contest;
    QString m_stage;
    QString m_problem;
    QString m_themeName;
    QTimer m_refresh;
    int m_playing = 0;
    int m_judged = 0;
    int m_skips = 0;
    bool m_open = false;
    bool m_loaded = false;
    bool m_dealt = false;
    bool m_failed = false;
    bool m_sending = false;
    bool m_results = false;
    bool m_needsEmail = false;
};
