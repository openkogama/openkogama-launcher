#pragma once

#include <QColor>
#include <QList>
#include <QPixmap>
#include <QRect>
#include <QString>
#include <QWidget>
#include <functional>

void paintAvatar(QPainter &painter, const QRect &circle, const QString &name, const QPixmap &face = {});

class PersonRow : public QWidget
{
    Q_OBJECT

public:
    struct Link
    {
        QString text;
        std::function<void()> open;
    };

    static constexpr int RowHeight = 52;

    explicit PersonRow(const QString &name, QWidget *parent = nullptr);
    void setStatus(const QString &status);
    void setLine(const QString &text, const QColor &color = {});
    void setLinks(const QList<Link> &links);
    void setUnread(int unread);
    void setFace(const QPixmap &face);
    void setNarrow(bool narrow);

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void enterEvent(QEnterEvent *event) override;

private:
    QList<QRect> linkRects() const;
    QFont sized(int pixels) const;
    int linkAt(const QPoint &point) const;

    QString m_name;
    QString m_status;
    QPixmap m_face;
    QString m_line;
    QColor m_lineColor;
    QList<Link> m_links;
    int m_unread = 0;
    int m_hovered = -1;
    bool m_narrow = false;
};
