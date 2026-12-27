#pragma once

#include <QHash>
#include <QStyle>
#include <QTextBlock>
#include <QTextBrowser>

class QPushButton;
class QTextFrame;
class Social;

class ChatView : public QTextBrowser
{
    Q_OBJECT

public:
    struct Row
    {
        qint64 sender = 0;
        QString time;
        bool first = false;
    };

    static constexpr int Margin = 12;
    static constexpr int FaceSize = 32;
    static constexpr int Indent = FaceSize + 10;
    static constexpr int RightMargin = 12;

    ChatView(Social *social, int width);
    void showHtml(const QString &html, const QList<Row> &rows);
    QRect rowOf(int row) const;
    int rowUnder(const QPoint &point) const;
    bool overTime(const QPoint &point) const;
    int newTop() const;
    int textWidth() const;
    bool atEnd() const;
    void toEnd();
    void setPicture(const QString &name, const QPixmap &picture);
    QString buttonTo(const QString &link, const QString &text, bool primary);
    QSize buttonSize(const QString &text, bool primary) const;
    QString chipTo(const QString &link, const QString &emote, int count, bool mine);

protected:
    QVariant loadResource(int type, const QUrl &url) override;
    QMimeData *createMimeDataFromSelection() const override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void paintEvent(QPaintEvent *event) override;

private:
    struct Divider
    {
        QTextBlock block;
        bool fresh;
    };

    void hover(const QString &link);
    void track(const QPoint &point);
    void settle();
    QRect linkRect() const;
    QRectF cardRect(QTextFrame *card) const;
    QPushButton *buttonWith(const QString &text, bool primary) const;
    QPixmap drawButton(const QString &text, bool primary, QStyle::State state) const;

    Social *m_social;
    QPushButton *m_plain;
    QPushButton *m_primary;
    QHash<QString, std::pair<QString, bool>> m_buttons;
    QList<Row> m_rows;
    QHash<int, QTextBlock> m_starts;
    QList<Divider> m_dividers;
    QList<QTextFrame *> m_cards;
    QString m_link;
    bool m_pressed = false;
    int m_row = -1;
    int m_content = 0;
};
