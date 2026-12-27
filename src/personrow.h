#pragma once

#include <QList>
#include <QPixmap>
#include <QRect>
#include <QString>
#include <QWidget>
#include <functional>

class QHBoxLayout;
class QIcon;

void paintStatus(QPainter &painter, const QRectF &circle, const QString &status);
void paintAvatar(QPainter &painter, const QRect &square, const QList<QPixmap> &faces, const QString &status = {});
void paintBadge(QPainter &painter, const QPoint &right, const QString &text);
QIcon joinIcon(bool plain, int size, qreal ratio);

class PersonRow : public QWidget
{
    Q_OBJECT

public:
    enum class Kind { Tool, Join, Word };

    struct Action
    {
        QString icon;
        QString text;
        std::function<void()> run;
        Kind kind = Kind::Tool;
    };

    static constexpr int RowHeight = 48;
    static constexpr int TallHeight = 54;
    static constexpr int AvatarSize = 36;

    explicit PersonRow(const QString &name, QWidget *parent = nullptr);
    void setFaces(const QList<QPixmap> &faces);
    void setFaceless();
    void setStatus(const QString &status);
    void setLine(const QString &line);
    void setPicture(const QPixmap &picture);
    void setActions(const QList<Action> &actions);
    void setBadge(const QString &badge);
    void setNarrow(bool narrow);
    void setOpen(bool open);

signals:
    void clicked();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QString m_name;
    QString m_line;
    QString m_status;
    QString m_badge;
    QList<QPixmap> m_faces;
    QPixmap m_picture;
    QPixmap m_faded;
    QHBoxLayout *m_actions;
    int m_actionsWidth = 0;
    bool m_faceless = false;
    bool m_tall = false;
    bool m_narrow = false;
    bool m_open = false;
    bool m_cut = false;
};
