#include "tilegrid.h"
#include "centereddelegate.h"
#include "theme.h"
#include <QCoreApplication>
#include <QHoverEvent>
#include <QScrollBar>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QStyle>
#include <algorithm>

namespace {

class Restyle : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::StyleChange) {
            auto *list = static_cast<QWidget *>(watched);
            QCoreApplication::postEvent(list, new QResizeEvent(list->size(), list->size()));
        }
        return false;
    }
};

int shownIn(const QListWidget *list)
{
    int shown = 0;
    for (int i = 0; i < list->count(); ++i)
        if (!list->item(i)->isHidden()) ++shown;
    return shown;
}

struct Layout
{
    QSize image;
    QSize grid;
    int height = 0;
    int columns = 1;
    int shown = 0;
    int spacing = 0;
};

Layout measure(QListWidget *list, const QSize &tile, bool portrait, int available)
{
    const bool overlay = Theme::style() == "retro";
    const bool wide = tile == TileGrid::WideTile;
    const QSize image = list->property(CenteredDelegate::DetailsProperty).toBool() ? TileGrid::ShareImage : TileGrid::WideImage;
    const int spacing = overlay ? CenteredDelegate::OverlayGap : CenteredDelegate::Gap;
    const int textHeight = overlay ? CenteredDelegate::captionHeight(list->font(), list) : 40;
    const int shown = shownIn(list);
    const int columns = std::max(1, (available + spacing) / (tile.width() + spacing));
    const int column = std::max(tile.width(), available / columns);
    const int width = std::max(tile.width(), (column * columns - spacing * (columns - 1)) / columns);
    Layout layout;
    layout.image = QSize(width, !overlay ? width * tile.height() / tile.width()
        : wide ? width * image.height() / image.width() : portrait ? width * 136 / 100 : width);
    layout.grid = QSize(column, layout.image.height() + textHeight + spacing);
    layout.height = (shown + columns - 1) / columns * layout.grid.height() - spacing;
    layout.columns = columns;
    layout.shown = shown;
    layout.spacing = spacing;
    return layout;
}

}

void TileList::setChat(QWidget *area, const QSize &corner)
{
    if (m_area == area && m_corner == corner) return;
    m_area = area;
    m_corner = corner;
    QCoreApplication::postEvent(this, new QResizeEvent(size(), size()));
}

QSize TileList::covered() const
{
    if (!m_area || m_corner.isEmpty()) return {0, 0};
    const QPoint end = mapTo(m_area, QPoint(width(), height()));
    return {std::max(0, m_corner.width() - m_area->width() + end.x()), std::max(0, m_corner.height() - m_area->height() + end.y())};
}

void TileList::setRows(int wide, int wideColumns, int columns, int shown)
{
    m_shown = shown;
    if (wide == m_wide && wideColumns == m_wideColumns && columns == m_columns) return;
    m_wide = wide;
    m_wideColumns = wideColumns;
    m_columns = columns;
    scheduleDelayedItemsLayout();
}

void TileList::doItemsLayout()
{
    QListWidget::doItemsLayout();
    if (m_corner.isEmpty()) return;
    if (shownIn(this) != m_shown) QCoreApplication::postEvent(this, new QResizeEvent(size(), size()));
    if (m_columns == 0) return;
    const QSize cell = gridSize();
    int row = 0, column = 0;
    for (int i = 0; i < count(); ++i) {
        if (item(i)->isHidden()) continue;
        setPositionForIndex(QPoint(column * cell.width(), row * cell.height()), model()->index(i, 0));
        if (++column < (row < m_wide ? m_wideColumns : m_columns)) continue;
        column = 0;
        ++row;
    }
}

namespace TileGrid {

void setup(QListWidget *list, QObject *resizeFilter)
{
    list->setItemDelegate(new CenteredDelegate(list));
    list->setViewMode(QListView::IconMode);
    list->setResizeMode(QListView::Adjust);
    list->setMovement(QListView::Free);
    list->setDragDropMode(QAbstractItemView::NoDragDrop);
    list->setWordWrap(true);
    list->setUniformItemSizes(true);
    list->setFrameShape(QFrame::NoFrame);
    list->setFocusPolicy(Qt::StrongFocus);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setTextElideMode(Qt::ElideRight);
    list->installEventFilter(resizeFilter);
    list->installEventFilter(new Restyle(list));
    QObject::connect(list->verticalScrollBar(), &QScrollBar::rangeChanged, list, [list]() {
        QCoreApplication::postEvent(list, new QResizeEvent(list->size(), list->size()));
    });
    QObject::connect(list->verticalScrollBar(), &QScrollBar::valueChanged, list, [list]() {
        QHoverEvent leave(QEvent::HoverLeave, QPointF(-1, -1), QPointF(-1, -1), QPointF(-1, -1));
        QCoreApplication::sendEvent(list->viewport(), &leave);
    });
}

void fit(QListWidget *list, const QSize &tile, bool portrait)
{
    const bool overlay = Theme::style() == "retro";
    list->setProperty(CenteredDelegate::OverlayProperty, !overlay ? 0 : tile == WideTile ? 1 : 2);
    const int bar = list->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, list->verticalScrollBar()) + 1;
    const QSize room = list->contentsRect().size();
    auto *tiles = qobject_cast<TileList *>(list);
    const QSize covered = tiles ? tiles->covered() : QSize(0, 0);
    const int free = room.height() - covered.height();
    Layout layout;
    int wide = 0, wideColumns = 0, columns = 0;
    for (const int reserve : {overlay ? 1 : bar, bar}) {
        wide = columns = wideColumns = 0;
        layout = measure(list, tile, portrait, room.width() - reserve);
        if (covered.width() > 0 && layout.height > free) {
            layout = measure(list, tile, portrait, room.width() - covered.width());
            wide = std::max(0, (free + layout.spacing) / layout.grid.height());
            if (overlay && layout.columns > 1)
                layout.grid.setWidth((room.width() - covered.width() - layout.image.width()) / (layout.columns - 1));
            wideColumns = std::max(layout.columns, 1 + (room.width() - reserve - layout.image.width()) / layout.grid.width());
            columns = layout.columns;
            const int left = std::max(0, layout.shown - wide * wideColumns);
            const int rows = left > 0 ? wide + (left + layout.columns - 1) / layout.columns : (layout.shown + wideColumns - 1) / wideColumns;
            layout.height = rows * layout.grid.height() - layout.spacing;
        }
        const bool scrolls = layout.height > room.height();
        if (overlay) list->setVerticalScrollBarPolicy(scrolls || reserve == bar ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
        if (reserve == bar || !scrolls) break;
    }
    if (!overlay && list->verticalScrollBarPolicy() != Qt::ScrollBarAsNeeded) list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    list->setProperty(CenteredDelegate::PlacedProperty, columns > 0);
    if (list->iconSize() != layout.image) list->setIconSize(layout.image);
    if (list->gridSize() != layout.grid) list->setGridSize(layout.grid);
    if (tiles) tiles->setRows(wide, wideColumns, columns, layout.shown);
}

QPixmap backdrop(const QSize &size, const QColor &background)
{
    QPixmap pixmap(size);
    if (Theme::style() == "retro") {
        pixmap.fill(QColor(0, 0, 0, 80));
        return pixmap;
    }
    pixmap.fill(background);
    QPainter painter(&pixmap);
    painter.fillRect(pixmap.rect(), QColor(0, 0, 0, background.lightness() > 128 ? 15 : 46));
    return pixmap;
}

QPixmap placeholder(const QSize &size, const QColor &background)
{
    QPixmap pixmap = backdrop(size, background);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool light = background.lightness() > 128;
    const qreal scale = std::min(size.width(), size.height()) * 0.4 / 24;
    painter.translate((size.width() - 24 * scale) / 2, (size.height() - 24 * scale) / 2);
    painter.scale(scale, scale);
    painter.setPen(QPen(light ? QColor(0, 0, 0, 64) : QColor(255, 255, 255, 77), 1.6, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    QPainterPath cube;
    cube.moveTo(12, 3);
    cube.lineTo(3, 7.5);
    cube.lineTo(3, 16.5);
    cube.lineTo(12, 21);
    cube.lineTo(21, 16.5);
    cube.lineTo(21, 7.5);
    cube.closeSubpath();
    cube.moveTo(3, 7.5);
    cube.lineTo(12, 12);
    cube.lineTo(21, 7.5);
    cube.moveTo(12, 12);
    cube.lineTo(12, 21);
    painter.drawPath(cube);
    return pixmap;
}

QPixmap cover(const QPixmap &image, const QSize &size)
{
    QPixmap scaled = image.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    return scaled.copy((scaled.width() - size.width()) / 2, (scaled.height() - size.height()) / 2, size.width(), size.height());
}

QPixmap wide(const QPixmap &image)
{
    QPixmap scaled = image.scaledToHeight(WideImage.height(), Qt::SmoothTransformation);
    const int widest = WideImage.height() * ShareImage.width() / ShareImage.height();
    if (scaled.width() < WideImage.width()) return cover(image, WideImage);
    if (scaled.width() > widest) return scaled.copy((scaled.width() - widest) / 2, 0, widest, scaled.height());
    return scaled;
}

QIcon icon(const QPixmap &pixmap)
{
    QIcon result;
    result.addPixmap(pixmap, QIcon::Normal);
    result.addPixmap(pixmap, QIcon::Selected);
    return result;
}

}
