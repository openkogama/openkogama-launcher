#ifndef CENTEREDDELEGATE_H
#define CENTEREDDELEGATE_H

#include <QIcon>
#include <QLineEdit>
#include <QListView>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <algorithm>

class CenteredDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    static constexpr int SubtitleRole = Qt::UserRole + 20;
    static constexpr int Gap = 16;
    static constexpr int OverlayGap = 10;
    static constexpr const char *OverlayProperty = "tileOverlay";
    static constexpr const char *DetailsProperty = "tileDetails";
    static constexpr const char *PlacedProperty = "tilePlaced";

    void setBadgeRole(int role) { m_badgeRole = role; }

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QWidget *editor = QStyledItemDelegate::createEditor(parent, option, index);
        if (auto *line = qobject_cast<QLineEdit *>(editor))
            line->setAlignment(overlaid(option) ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignCenter);
        return editor;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem fit = fitted(option);
        const bool selected = fit.state & QStyle::State_Selected;
        const bool hovered = fit.state & QStyle::State_MouseOver;
        if (overlaid(option)) {
            paintOverlaid(painter, fit, index, selected, hovered);
            return;
        }
        fit.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus | QStyle::State_MouseOver);
        QStyledItemDelegate::paint(painter, fit, index);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        QPainterPath corners;
        corners.addRect(QRectF(fit.rect));
        QPainterPath rounded;
        rounded.addRoundedRect(QRectF(fit.rect), Radius + 1, Radius + 1);
        painter->fillPath(corners.subtracted(rounded), option.palette.color(QPalette::Window));

        const QString subtitle = index.data(SubtitleRole).toString();
        if (!subtitle.isEmpty()) {
            const QRect label = fit.rect.adjusted(4, fit.decorationSize.height(), -4, 0);
            const int line = fit.fontMetrics.height();
            const QRect title(label.left(), label.center().y() - line, label.width(), line);
            painter->setFont(fit.font);
            painter->setPen(fit.palette.color(QPalette::WindowText));
            painter->drawText(title, Qt::AlignCenter, fit.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, title.width()));
            painter->setPen(fit.palette.color(QPalette::Disabled, QPalette::WindowText));
            painter->drawText(title.translated(0, line), Qt::AlignCenter, fit.fontMetrics.elidedText(subtitle, Qt::ElideRight, title.width()));
        }
        painter->setRenderHint(QPainter::Antialiasing);
        const QColor accent = option.palette.color(QPalette::Active, QPalette::Highlight);
        const QRectF frame = QRectF(fit.rect).adjusted(1, 1, -1, -1);
        if (selected) {
            painter->setPen(QPen(accent, 2));
            painter->drawRoundedRect(frame, Radius, Radius);
        } else if (hovered) {
            painter->setPen(QPen(option.palette.color(QPalette::Mid), 1));
            painter->drawRoundedRect(frame, Radius, Radius);
        }

        if (m_badgeRole >= 0 && index.data(m_badgeRole).toBool()) {
            const QRectF badge(fit.rect.right() - 27, fit.rect.top() + 5, 22, 22);
            painter->setPen(Qt::NoPen);
            painter->setBrush(accent);
            painter->drawEllipse(badge);
            QPainterPath check;
            check.moveTo(badge.left() + 6, badge.center().y());
            check.lineTo(badge.left() + 10, badge.center().y() + 4);
            check.lineTo(badge.right() - 6, badge.top() + 7);
            painter->setPen(QPen(option.palette.color(QPalette::HighlightedText), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(check);
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (auto *view = qobject_cast<const QListView *>(option.widget); view && view->gridSize().isValid())
            return view->gridSize();
        return QStyledItemDelegate::sizeHint(option, index);
    }

    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        auto *view = qobject_cast<const QListView *>(option.widget);
        if (!view || !view->gridSize().isValid()) {
            QStyledItemDelegate::updateEditorGeometry(editor, option, index);
            return;
        }
        const QStyleOptionViewItem fit = fitted(option);
        const QRect tile = fit.rect;
        const int height = editor->sizeHint().height();
        if (overlaid(option)) {
            QFont bold = fit.font;
            bold.setBold(true);
            const int center = imageBottom(fit, index) + 8 + QFontMetrics(bold).height() / 2;
            editor->setGeometry(tile.left() + 4, center - height / 2, tile.width() - 8, height);
            return;
        }
        const QRect label = tile.adjusted(4, option.decorationSize.height(), -4, 0);
        editor->setGeometry(label.left(), label.center().y() - height / 2, label.width(), height);
    }

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        if (auto *view = qobject_cast<const QListView *>(option->widget); view && view->gridSize().isValid() && !overlaid(*option))
{
            QPixmap pixmap = cropped(option->icon, view->iconSize());
            if (!pixmap.isNull() && pixmap.width() < view->iconSize().width())
                pixmap = pixmap.scaled(view->iconSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            option->icon = QIcon(pixmap);
            if (!pixmap.isNull()) option->decorationSize = view->iconSize();
        }
        if (!index.data(SubtitleRole).toString().isEmpty())
            option->text.clear();
    }

private:
    static QPixmap cropped(const QIcon &icon, const QSize &shape)
    {
        const QList<QSize> sizes = icon.availableSizes();
        if (sizes.isEmpty() || shape.isEmpty()) return QPixmap();
        const QPixmap pixmap = icon.pixmap(sizes.first());
        const QSize part = shape.scaled(pixmap.size(), Qt::KeepAspectRatio);
        if (part == pixmap.size()) return pixmap;
        return pixmap.copy((pixmap.width() - part.width()) / 2, (pixmap.height() - part.height()) / 2, part.width(), part.height());
    }

public:
    static constexpr const char *LinesProperty = "tileLines";

    static int captionHeight(const QFont &font, const QWidget *list)
    {
        QFont bold = font;
        bold.setBold(true);
        const int lines = list && list->property(LinesProperty).toInt() == 1 ? 1 : 2;
        return lines * QFontMetrics(bold).height() + 16;
    }

private:
    static bool overlaid(const QStyleOptionViewItem &option)
    {
        return option.widget && option.widget->property(OverlayProperty).toInt() > 0;
    }

    static int wideHeight(const QStyleOptionViewItem &fit, const QModelIndex &index)
    {
        const QList<QSize> sizes = index.data(Qt::DecorationRole).value<QIcon>().availableSizes();
        const QSize full = sizes.isEmpty() ? QSize() : sizes.first();
        const int width = fit.rect.width();
        const int height = fit.rect.height() - captionHeight(fit.font, fit.widget);
        if (fit.widget->property(OverlayProperty).toInt() == 2 || full.isEmpty() || full.width() * height <= full.height() * width) return 0;
        return width * full.height() / full.width();
    }

    static int imageBottom(const QStyleOptionViewItem &fit, const QModelIndex &index)
    {
        const int wide = wideHeight(fit, index);
        return fit.rect.top() + (wide ? wide : fit.rect.height() - captionHeight(fit.font, fit.widget));
    }

    void paintOverlaid(QPainter *painter, const QStyleOptionViewItem &fit, const QModelIndex &index, bool selected, bool hovered) const
    {
        painter->save();
        painter->setClipRect(fit.rect);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
        const int caption = captionHeight(fit.font, fit.widget);
        const QRect area(fit.rect.left(), fit.rect.top(), fit.rect.width(), fit.rect.height() - caption);
        if (const int wide = wideHeight(fit, index))
            painter->drawPixmap(QRect(area.left(), area.top(), area.width(), wide), icon.pixmap(icon.availableSizes().first()));
        else
            painter->drawPixmap(area, cropped(icon, area.size()));
        const int bottom = imageBottom(fit, index);
        const QRect tile(fit.rect.left(), fit.rect.top(), fit.rect.width(), bottom - fit.rect.top() + caption);
        if (hovered || selected)
            painter->fillRect(QRect(tile.left(), bottom, tile.width(), caption), QColor(255, 255, 255, selected ? 18 : 10));

        QFont bold = fit.font;
        bold.setBold(true);
        const QFontMetrics metrics(bold);
        const int line = metrics.height();
        painter->setFont(bold);
        QRect text(tile.left() + 10, bottom + 8, tile.width() - 20, line);
        painter->setPen(QColor(0xf8, 0xf8, 0xf8));
        painter->drawText(text, Qt::AlignLeft | Qt::AlignVCenter, metrics.elidedText(index.data().toString(), Qt::ElideRight, text.width()));
        const QString subtitle = index.data(SubtitleRole).toString();
        if (!subtitle.isEmpty()) {
            text.translate(0, line);
            painter->setPen(QColor(0x8a, 0x95, 0x9e));
            painter->drawText(text, Qt::AlignLeft | Qt::AlignVCenter, metrics.elidedText(subtitle, Qt::ElideRight, text.width()));
        }

        const QColor accent = fit.palette.color(QPalette::Active, QPalette::Highlight);
        if (selected) {
            painter->setPen(QPen(QColor(0x5f, 0xc1, 0xc8), 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            painter->drawRect(QRectF(tile).adjusted(1, 1, -1, -1));
        }
        if (m_badgeRole >= 0 && index.data(m_badgeRole).toBool()) {
            painter->setRenderHint(QPainter::Antialiasing);
            const QRectF badge(fit.rect.right() - 27, fit.rect.top() + 5, 22, 22);
            painter->setPen(Qt::NoPen);
            painter->setBrush(accent);
            painter->drawEllipse(badge);
            QPainterPath check;
            check.moveTo(badge.left() + 6, badge.center().y());
            check.lineTo(badge.left() + 10, badge.center().y() + 4);
            check.lineTo(badge.right() - 6, badge.top() + 7);
            painter->setPen(QPen(fit.palette.color(QPalette::HighlightedText), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(check);
        }
        painter->restore();
    }

    static QStyleOptionViewItem fitted(const QStyleOptionViewItem &option)
    {
        QStyleOptionViewItem fit = option;
        auto *view = qobject_cast<const QListView *>(option.widget);
        if (!view || !view->gridSize().isValid()) return fit;
        const QSize grid = view->gridSize();
        const int tile = view->iconSize().width();
        const int columns = std::max(1, view->viewport()->width() / grid.width());
        const int column = std::clamp(qRound(double(option.rect.left()) / grid.width()), 0, columns - 1);
        const int span = overlaid(option) ? view->viewport()->width() : columns * grid.width();
        const int left = view->property(PlacedProperty).toBool() ? option.rect.left() : columns > 1 ? column * (span - tile) / (columns - 1) : 0;
        fit.rect = QRect(left, option.rect.top(), tile, grid.height() - (overlaid(option) ? OverlayGap : Gap));
        return fit;
    }

    static constexpr int Radius = 4;
    int m_badgeRole = -1;
};

#endif // CENTEREDDELEGATE_H
