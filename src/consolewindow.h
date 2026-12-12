#ifndef CONSOLEWINDOW_H
#define CONSOLEWINDOW_H

#include <QDateTime>
#include <QProcess>
#include <QTimer>
#include <QWidget>

class QPlainTextEdit;
class QPushButton;
class QTabWidget;

class ConsoleWindow : public QWidget
{
    Q_OBJECT

public:
    explicit ConsoleWindow(const QString &game, QWidget *parent = nullptr);

    void follow(const char *label, const QString &path);
    void followNewest(const char *label, const QString &directory, bool onlyNewLines = false);
    void gameFinished(int exitCode, QProcess::ExitStatus status);
    void note(const QString &text);

signals:
    void crashed();

protected:
    void changeEvent(QEvent *event) override;

private:
    struct Source {
        const char *label = nullptr;
        QPlainTextEdit *view = nullptr;
        QString path;
        QString directory;
        qint64 offset = 0;
        QByteArray partial;
    };

    void retranslate();
    void addSource(const char *label, const QString &path, const QString &directory, qint64 offset = 0);
    void poll();
    void append(int source, const QString &line);
    void reportCrash(int source);

    QString m_game;
    QTabWidget *m_tabs;
    QPushButton *m_copy;
    QPushButton *m_close;
    QList<Source> m_sources;
    QTimer m_timer;
    QDateTime m_started = QDateTime::currentDateTime();
    bool m_crashed = false;
};

#endif
