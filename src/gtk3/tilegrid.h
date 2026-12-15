#pragma once

#include "core/imageutil.h"

#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct TileItem {
    std::string key;
    int id = 0;
    std::string title;
    std::string subtitle;
    std::string tooltip;
    PixbufPtr pixbuf;
    std::string rawData; // optional binary payload (e.g. PNG or 3D model/avatar data)
    bool badge = false;
    bool platformer = false;
    bool visible = true;
    bool selected = false;
};

class TileGrid {
public:
    static constexpr int WideImageW = 400;
    static constexpr int WideImageH = 222;
    static constexpr int ShareImageW = 400;
    static constexpr int ShareImageH = 160;
    static constexpr int SquareImageW = 240;
    static constexpr int SquareImageH = 240;
    static constexpr int WideTileW = 190;
    static constexpr int WideTileH = 76;
    static constexpr int SquareTileW = 120;
    static constexpr int SquareTileH = 120;
    static constexpr int Spacing = 16;
    static constexpr int TextHeight = 40;

    TileGrid(int baseTileW, int baseTileH, bool multiSelect = false);
    ~TileGrid();

    GtkWidget *widget() const { return m_scrolled; }

    void clear();
    size_t addItem(TileItem item);
    size_t count() const { return m_items.size(); }
    TileItem &item(size_t idx) { return m_items[idx]; }
    const TileItem &item(size_t idx) const { return m_items[idx]; }
    int findByKey(const std::string &key) const;
    int findById(int id) const;

    void setItemPixbuf(size_t idx, PixbufPtr pb);
    void setItemTitle(size_t idx, const std::string &title);
    void setItemSubtitle(size_t idx, const std::string &subtitle);
    void setItemTooltip(size_t idx, const std::string &tooltip);
    void setItemBadge(size_t idx, bool badge);
    void setItemVisible(size_t idx, bool visible);

    // Selection
    void selectIndex(int idx, bool scrollIntoView = false);
    void selectByKey(const std::string &key, bool scrollIntoView = false);
    void selectById(int id, bool scrollIntoView = false);
    void selectAll();
    void clearSelection();
    int currentIndex() const { return m_currentIndex; }
    std::vector<size_t> selectedIndices() const;
    size_t visibleCount() const;

    // Trigger inline rename popover on current item
    void beginRename(size_t idx);

    // Refresh layout & redraw after bulk edits
    void rebuildLayout();
    void queueDraw();

    // Callbacks
    std::function<void()> onSelectionChanged;
    std::function<void(size_t idx)> onItemActivated;
    std::function<void(int idx, GdkEventButton *event)> onContextMenu; // idx == -1 if empty space
    std::function<void(size_t idx, const std::string &newTitle)> onItemRenamed;
    std::function<void()> onDeletePressed;
    std::function<void()> onRefreshPressed;
    std::function<void()> onNearBottom;

private:
    void computeLayout(int availableWidth);
    int hitTest(double x, double y) const;
    void draw(cairo_t *cr);
    void emitSelectionChanged();

    GtkWidget *m_scrolled = nullptr;
    GtkWidget *m_area = nullptr;

    int m_baseW = WideTileW;
    int m_baseH = WideTileH;
    bool m_multiSelect = false;

    std::vector<TileItem> m_items;
    std::vector<size_t> m_visibleOrder;

    int m_columns = 1;
    int m_tileW = WideTileW;
    int m_tileH = WideTileH;
    int m_cellW = WideTileW + Spacing;
    int m_cellH = WideTileH + TextHeight + Spacing;
    int m_leftOffset = 0;

    int m_currentIndex = -1;
    int m_anchorIndex = -1;
    int m_hoverIndex = -1;
    int m_lastWidth = 0;
};
