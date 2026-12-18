#pragma once

#include <QColor>
#include <QIcon>
#include <QListWidget>
#include <QPixmap>
#include <QSize>

class QObject;

class TileList : public QListWidget
{
    Q_OBJECT

public:
    using QListWidget::QListWidget;
    void setChat(QWidget *area, const QSize &corner);
    QSize covered() const;
    void setRows(int wide, int wideColumns, int columns, int shown);

protected:
    void doItemsLayout() override;

private:
    QWidget *m_area = nullptr;
    QSize m_corner{0, 0};
    int m_wide = 0;
    int m_wideColumns = 0;
    int m_columns = 0;
    int m_shown = 0;
};

namespace TileGrid {

inline const QSize WideImage(400, 222);
inline const QSize ShareImage(400, 160);
inline const QSize SquareImage(240, 240);
inline const QSize WideTile(190, 76);
inline const QSize SquareTile(120, 120);

void setup(QListWidget *list, QObject *resizeFilter);
void fit(QListWidget *list, const QSize &tile, bool portrait = false);
QPixmap backdrop(const QSize &size, const QColor &background);
QPixmap placeholder(const QSize &size, const QColor &background);
QPixmap cover(const QPixmap &image, const QSize &size);
QPixmap wide(const QPixmap &image);
QIcon icon(const QPixmap &pixmap);

}
