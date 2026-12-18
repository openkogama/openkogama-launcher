#ifndef ARCHIVEPAGE_H
#define ARCHIVEPAGE_H

#include "links.h"

#include <QUrl>
#include <QWidget>

class ArchiveBrowser;
class QStackedWidget;
class QTabBar;

class ArchivePage : public QWidget
{
    Q_OBJECT

public:
    explicit ArchivePage(QWidget *parent = nullptr);

    void load();

signals:
    void importRequested(const ImportRequest &request, const QUrl &thumbnailUrl);
    void shareRequested(const ImportRequest &request);
    void clientForYearRequested(const QString &published, const QString &mapName);

protected:
    void changeEvent(QEvent *event) override;

private:
    void retranslate();

    QTabBar *m_kinds;
    QStackedWidget *m_stack;
};

#endif // ARCHIVEPAGE_H
