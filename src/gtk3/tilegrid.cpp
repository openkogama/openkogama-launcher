#include "tilegrid.h"
#include "theme.h"
#include "core/gtkutil.h"
#include "core/util.h"

#include <cairo.h>
#include <gdk/gdkkeysyms.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr double Radius = 4.0;
constexpr int ScrollThreshold = 240;

void roundedRectPath(cairo_t *cr, double x, double y, double w, double h, double r) {
    constexpr double deg = 3.14159265358979323846 / 180.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -90 * deg, 0 * deg);
    cairo_arc(cr, x + w - r, y + h - r, r, 0 * deg, 90 * deg);
    cairo_arc(cr, x + r, y + h - r, r, 90 * deg, 180 * deg);
    cairo_arc(cr, x + r, y + r, r, 180 * deg, 270 * deg);
    cairo_close_path(cr);
}

} // namespace

TileGrid::TileGrid(int baseTileW, int baseTileH, bool multiSelect)
    : m_baseW(baseTileW), m_baseH(baseTileH), m_multiSelect(multiSelect) {
    m_scrolled = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(m_scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(m_scrolled), GTK_SHADOW_NONE);
    GtkUtil::addClass(m_scrolled, "tile-grid");

    m_area = gtk_drawing_area_new();
    gtk_widget_set_can_focus(m_area, TRUE);
    gtk_widget_set_has_tooltip(m_area, TRUE);
    gtk_widget_add_events(m_area,
                          GDK_BUTTON_PRESS_MASK | GDK_POINTER_MOTION_MASK |
                              GDK_LEAVE_NOTIFY_MASK | GDK_KEY_PRESS_MASK);
    gtk_container_add(GTK_CONTAINER(m_scrolled), m_area);

    g_signal_connect(m_area, "draw", G_CALLBACK(+[](GtkWidget *, cairo_t *cr, gpointer data) -> gboolean {
        static_cast<TileGrid *>(data)->draw(cr);
        return FALSE;
    }), this);

    g_signal_connect(m_scrolled, "size-allocate",
                     G_CALLBACK(+[](GtkWidget *, GdkRectangle *alloc, gpointer data) {
                         auto *self = static_cast<TileGrid *>(data);
                         if (alloc->width > 20 && alloc->width != self->m_lastWidth) {
                             self->m_lastWidth = alloc->width;
                             self->computeLayout(alloc->width - 16);
                         }
                     }),
                     this);

    g_signal_connect(m_area, "motion-notify-event",
                     G_CALLBACK(+[](GtkWidget *, GdkEventMotion *ev, gpointer data) -> gboolean {
                         auto *self = static_cast<TileGrid *>(data);
                         int hit = self->hitTest(ev->x, ev->y);
                         if (hit != self->m_hoverIndex) {
                             self->m_hoverIndex = hit;
                             self->queueDraw();
                         }
                         return FALSE;
                     }),
                     this);

    g_signal_connect(m_area, "leave-notify-event",
                     G_CALLBACK(+[](GtkWidget *, GdkEventCrossing *, gpointer data) -> gboolean {
                         auto *self = static_cast<TileGrid *>(data);
                         if (self->m_hoverIndex != -1) {
                             self->m_hoverIndex = -1;
                             self->queueDraw();
                         }
                         return FALSE;
                     }),
                     this);

    g_signal_connect(m_area, "query-tooltip",
                     G_CALLBACK(+[](GtkWidget *, gint x, gint y, gboolean, GtkTooltip *tip, gpointer data) -> gboolean {
                         auto *self = static_cast<TileGrid *>(data);
                         int hit = self->hitTest(x, y);
                         if (hit < 0 || static_cast<size_t>(hit) >= self->m_items.size()) return FALSE;
                         const std::string &tt = self->m_items[static_cast<size_t>(hit)].tooltip;
                         if (tt.empty()) return FALSE;
                         gtk_tooltip_set_text(tip, tt.c_str());
                         return TRUE;
                     }),
                     this);

    g_signal_connect(m_area, "button-press-event",
                     G_CALLBACK(+[](GtkWidget *w, GdkEventButton *ev, gpointer data) -> gboolean {
                         auto *self = static_cast<TileGrid *>(data);
                         gtk_widget_grab_focus(w);
                         int hit = self->hitTest(ev->x, ev->y);

                         if (ev->button == 3) {
                             if (hit >= 0) {
                                 if (!self->m_items[static_cast<size_t>(hit)].selected) {
                                     self->selectIndex(hit, false);
                                 }
                             }
                             if (self->onContextMenu) self->onContextMenu(hit, ev);
                             return TRUE;
                         }

                         if (ev->button == 1) {
                             if (hit < 0) {
                                 self->clearSelection();
                                 return TRUE;
                             }
                             if (ev->type == GDK_2BUTTON_PRESS) {
                                 self->selectIndex(hit, false);
                                 if (self->onItemActivated) self->onItemActivated(static_cast<size_t>(hit));
                                 return TRUE;
                             }
                             bool ctrl = (ev->state & GDK_CONTROL_MASK) != 0;
                             bool shift = (ev->state & GDK_SHIFT_MASK) != 0;
                             if (self->m_multiSelect && ctrl) {
                                 auto &it = self->m_items[static_cast<size_t>(hit)];
                                 it.selected = !it.selected;
                                 self->m_currentIndex = hit;
                                 self->m_anchorIndex = hit;
                                 self->queueDraw();
                                 self->emitSelectionChanged();
                             } else if (self->m_multiSelect && shift && self->m_anchorIndex >= 0) {
                                 int posA = -1;
                                 int posB = -1;
                                 for (size_t i = 0; i < self->m_visibleOrder.size(); ++i) {
                                     if (static_cast<int>(self->m_visibleOrder[i]) == self->m_anchorIndex) posA = static_cast<int>(i);
                                     if (static_cast<int>(self->m_visibleOrder[i]) == hit) posB = static_cast<int>(i);
                                 }
                                 if (posA >= 0 && posB >= 0) {
                                     if (posA > posB) std::swap(posA, posB);
                                     for (auto &it : self->m_items) it.selected = false;
                                     for (int i = posA; i <= posB; ++i) {
                                         self->m_items[self->m_visibleOrder[static_cast<size_t>(i)]].selected = true;
                                     }
                                     self->m_currentIndex = hit;
                                     self->queueDraw();
                                     self->emitSelectionChanged();
                                 }
                             } else {
                                 self->selectIndex(hit, false);
                             }
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     this);

    g_signal_connect(m_area, "key-press-event",
                     G_CALLBACK(+[](GtkWidget *, GdkEventKey *ev, gpointer data) -> gboolean {
                         auto *self = static_cast<TileGrid *>(data);
                         if (ev->keyval == GDK_KEY_Return || ev->keyval == GDK_KEY_KP_Enter) {
                             if (self->m_currentIndex >= 0 && self->onItemActivated) {
                                 self->onItemActivated(static_cast<size_t>(self->m_currentIndex));
                                 return TRUE;
                             }
                         } else if (ev->keyval == GDK_KEY_Delete || ev->keyval == GDK_KEY_KP_Delete) {
                             if (self->onDeletePressed) {
                                 self->onDeletePressed();
                                 return TRUE;
                             }
                         } else if (ev->keyval == GDK_KEY_F5) {
                             if (self->onRefreshPressed) {
                                 self->onRefreshPressed();
                                 return TRUE;
                             }
                         } else if (ev->keyval == GDK_KEY_F2) {
                             if (self->m_currentIndex >= 0 && self->onItemRenamed) {
                                 self->beginRename(static_cast<size_t>(self->m_currentIndex));
                                 return TRUE;
                             }
                         } else if (self->m_multiSelect && (ev->state & GDK_CONTROL_MASK) &&
                                    (ev->keyval == GDK_KEY_a || ev->keyval == GDK_KEY_A)) {
                             self->selectAll();
                             return TRUE;
                         } else if (ev->keyval == GDK_KEY_Left || ev->keyval == GDK_KEY_Right ||
                                    ev->keyval == GDK_KEY_Up || ev->keyval == GDK_KEY_Down) {
                             if (self->m_visibleOrder.empty()) return FALSE;
                             int curPos = 0;
                             for (size_t i = 0; i < self->m_visibleOrder.size(); ++i) {
                                 if (static_cast<int>(self->m_visibleOrder[i]) == self->m_currentIndex) {
                                     curPos = static_cast<int>(i);
                                     break;
                                 }
                             }
                             int nextPos = curPos;
                             if (ev->keyval == GDK_KEY_Left) nextPos = std::max(0, curPos - 1);
                             else if (ev->keyval == GDK_KEY_Right) nextPos = std::min(static_cast<int>(self->m_visibleOrder.size()) - 1, curPos + 1);
                             else if (ev->keyval == GDK_KEY_Up) nextPos = std::max(0, curPos - self->m_columns);
                             else if (ev->keyval == GDK_KEY_Down) nextPos = std::min(static_cast<int>(self->m_visibleOrder.size()) - 1, curPos + self->m_columns);
                             self->selectIndex(static_cast<int>(self->m_visibleOrder[static_cast<size_t>(nextPos)]), true);
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     this);

    GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(m_scrolled));
    g_signal_connect(vadj, "value-changed",
                     G_CALLBACK(+[](GtkAdjustment *adj, gpointer data) {
                         auto *self = static_cast<TileGrid *>(data);
                         if (self->m_hoverIndex != -1) {
                             self->m_hoverIndex = -1;
                             self->queueDraw();
                         }
                         double val = gtk_adjustment_get_value(adj);
                         double upper = gtk_adjustment_get_upper(adj);
                         double page = gtk_adjustment_get_page_size(adj);
                         if (upper - (val + page) <= ScrollThreshold && self->onNearBottom) {
                             self->onNearBottom();
                         }
                     }),
                     this);
}

TileGrid::~TileGrid() = default;

void TileGrid::clear() {
    m_items.clear();
    m_visibleOrder.clear();
    m_currentIndex = -1;
    m_anchorIndex = -1;
    m_hoverIndex = -1;
    rebuildLayout();
}

size_t TileGrid::addItem(TileItem item) {
    size_t idx = m_items.size();
    m_items.push_back(std::move(item));
    return idx;
}

int TileGrid::findByKey(const std::string &key) const {
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].key == key) return static_cast<int>(i);
    }
    return -1;
}

int TileGrid::findById(int id) const {
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

void TileGrid::setItemPixbuf(size_t idx, PixbufPtr pb) {
    if (idx < m_items.size()) {
        m_items[idx].pixbuf = std::move(pb);
        queueDraw();
    }
}

void TileGrid::setItemTitle(size_t idx, const std::string &title) {
    if (idx < m_items.size()) {
        m_items[idx].title = title;
        queueDraw();
    }
}

void TileGrid::setItemSubtitle(size_t idx, const std::string &subtitle) {
    if (idx < m_items.size()) {
        m_items[idx].subtitle = subtitle;
        queueDraw();
    }
}

void TileGrid::setItemTooltip(size_t idx, const std::string &tooltip) {
    if (idx < m_items.size()) {
        m_items[idx].tooltip = tooltip;
    }
}

void TileGrid::setItemBadge(size_t idx, bool badge) {
    if (idx < m_items.size()) {
        m_items[idx].badge = badge;
        queueDraw();
    }
}

void TileGrid::setItemVisible(size_t idx, bool visible) {
    if (idx < m_items.size()) {
        m_items[idx].visible = visible;
        if (!visible) m_items[idx].selected = false;
    }
}

void TileGrid::selectIndex(int idx, bool scrollIntoView) {
    for (auto &it : m_items) it.selected = false;
    if (idx >= 0 && static_cast<size_t>(idx) < m_items.size() && m_items[static_cast<size_t>(idx)].visible) {
        m_items[static_cast<size_t>(idx)].selected = true;
        m_currentIndex = idx;
        m_anchorIndex = idx;
        if (scrollIntoView) {
            for (size_t vi = 0; vi < m_visibleOrder.size(); ++vi) {
                if (static_cast<int>(m_visibleOrder[vi]) == idx) {
                    int row = static_cast<int>(vi) / std::max(1, m_columns);
                    double y = row * m_cellH;
                    GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(m_scrolled));
                    double cur = gtk_adjustment_get_value(vadj);
                    double page = gtk_adjustment_get_page_size(vadj);
                    if (y < cur) gtk_adjustment_set_value(vadj, y);
                    else if (y + m_cellH > cur + page) gtk_adjustment_set_value(vadj, y + m_cellH - page);
                    break;
                }
            }
        }
    } else {
        m_currentIndex = -1;
        m_anchorIndex = -1;
    }
    queueDraw();
    emitSelectionChanged();
}

void TileGrid::selectByKey(const std::string &key, bool scrollIntoView) {
    int idx = findByKey(key);
    if (idx >= 0) selectIndex(idx, scrollIntoView);
}

void TileGrid::selectById(int id, bool scrollIntoView) {
    int idx = findById(id);
    if (idx >= 0) selectIndex(idx, scrollIntoView);
}

void TileGrid::selectAll() {
    if (!m_multiSelect) return;
    for (size_t idx : m_visibleOrder) m_items[idx].selected = true;
    if (!m_visibleOrder.empty() && m_currentIndex < 0) {
        m_currentIndex = static_cast<int>(m_visibleOrder.front());
    }
    queueDraw();
    emitSelectionChanged();
}

void TileGrid::clearSelection() {
    for (auto &it : m_items) it.selected = false;
    m_currentIndex = -1;
    m_anchorIndex = -1;
    queueDraw();
    emitSelectionChanged();
}

std::vector<size_t> TileGrid::selectedIndices() const {
    std::vector<size_t> out;
    for (size_t idx : m_visibleOrder) {
        if (m_items[idx].selected) out.push_back(idx);
    }
    if (out.empty() && m_currentIndex >= 0 && static_cast<size_t>(m_currentIndex) < m_items.size() &&
        m_items[static_cast<size_t>(m_currentIndex)].visible) {
        out.push_back(static_cast<size_t>(m_currentIndex));
    }
    return out;
}

size_t TileGrid::visibleCount() const {
    return m_visibleOrder.size();
}

void TileGrid::beginRename(size_t idx) {
    if (idx >= m_items.size() || !onItemRenamed) return;
    GtkWidget *toplevel = gtk_widget_get_toplevel(m_scrolled);
    GtkWindow *win = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : nullptr;
    auto res = GtkUtil::inputBox(win, "Rename", "New name:", m_items[idx].title);
    if (res) {
        std::string trimmed = Util::trim(*res);
        if (!trimmed.empty() && trimmed != m_items[idx].title) {
            onItemRenamed(idx, trimmed);
        }
    }
}

void TileGrid::rebuildLayout() {
    m_visibleOrder.clear();
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].visible) m_visibleOrder.push_back(i);
    }
    if (m_currentIndex >= 0 &&
        (static_cast<size_t>(m_currentIndex) >= m_items.size() || !m_items[static_cast<size_t>(m_currentIndex)].visible)) {
        m_currentIndex = -1;
    }
    int w = m_lastWidth > 20 ? (m_lastWidth - 16) : 640;
    computeLayout(w);
}

void TileGrid::computeLayout(int availableWidth) {
    int avail = std::max(m_baseW, availableWidth);
    m_columns = std::max(1, (avail + Spacing) / (m_baseW + Spacing));
    int column = std::max(m_baseW, avail / m_columns);
    m_tileW = std::max(m_baseW, (column * m_columns - Spacing * (m_columns - 1)) / m_columns);
    m_tileH = std::max(1, m_tileW * m_baseH / m_baseW);
    m_cellW = m_tileW + Spacing;
    m_cellH = m_tileH + TextHeight + Spacing;
    int usedW = m_columns * m_tileW + (m_columns - 1) * Spacing;
    m_leftOffset = std::max(0, (avail - usedW) / 2);

    int rows = (static_cast<int>(m_visibleOrder.size()) + m_columns - 1) / m_columns;
    int totalH = std::max(1, rows * m_cellH + 8);
    gtk_widget_set_size_request(m_area, -1, totalH);
    queueDraw();
}

void TileGrid::queueDraw() {
    if (m_area) gtk_widget_queue_draw(m_area);
}

void TileGrid::emitSelectionChanged() {
    if (onSelectionChanged) onSelectionChanged();
}

int TileGrid::hitTest(double x, double y) const {
    if (m_visibleOrder.empty() || m_columns <= 0) return -1;
    double rx = x - m_leftOffset;
    double ry = y - 4.0;
    if (rx < 0 || ry < 0) return -1;
    int col = static_cast<int>(rx) / m_cellW;
    int row = static_cast<int>(ry) / m_cellH;
    if (col < 0 || col >= m_columns) return -1;
    double inX = rx - col * m_cellW;
    double inY = ry - row * m_cellH;
    if (inX > m_tileW || inY > (m_tileH + TextHeight)) return -1;
    size_t vi = static_cast<size_t>(row) * m_columns + static_cast<size_t>(col);
    if (vi >= m_visibleOrder.size()) return -1;
    return static_cast<int>(m_visibleOrder[vi]);
}

void TileGrid::draw(cairo_t *cr) {
    bool dark = Theme::dark();
    if (Theme::style() == "retro") {
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.0);
    } else if (dark) {
        cairo_set_source_rgb(cr, 0x22 / 255.0, 0x22 / 255.0, 0x22 / 255.0);
    } else {
        cairo_set_source_rgb(cr, 0xF7 / 255.0, 0xF7 / 255.0, 0xF7 / 255.0);
    }
    cairo_paint(cr);

    double clipX1, clipY1, clipX2, clipY2;
    cairo_clip_extents(cr, &clipX1, &clipY1, &clipX2, &clipY2);

    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *font = pango_font_description_from_string("Sans 9.5");
    PangoFontDescription *subFont = pango_font_description_from_string("Sans 8.5");
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);

    for (size_t vi = 0; vi < m_visibleOrder.size(); ++vi) {
        size_t idx = m_visibleOrder[vi];
        const TileItem &it = m_items[idx];
        int row = static_cast<int>(vi) / m_columns;
        int col = static_cast<int>(vi) % m_columns;
        double x = m_leftOffset + col * m_cellW;
        double y = 4.0 + row * m_cellH;

        if (y + m_cellH < clipY1 || y > clipY2) continue;

        // Draw image clipped to rounded rect
        cairo_save(cr);
        roundedRectPath(cr, x, y, m_tileW, m_tileH, Radius);
        cairo_clip(cr);

        if (it.pixbuf) {
            int pw = gdk_pixbuf_get_width(it.pixbuf.get());
            int ph = gdk_pixbuf_get_height(it.pixbuf.get());
            if (pw > 0 && ph > 0) {
                cairo_translate(cr, x, y);
                cairo_scale(cr, static_cast<double>(m_tileW) / pw, static_cast<double>(m_tileH) / ph);
                gdk_cairo_set_source_pixbuf(cr, it.pixbuf.get(), 0, 0);
                cairo_paint(cr);
            }
        } else {
            if (dark) cairo_set_source_rgb(cr, 0x32 / 255.0, 0x32 / 255.0, 0x32 / 255.0);
            else cairo_set_source_rgb(cr, 0xE6 / 255.0, 0xE6 / 255.0, 0xE6 / 255.0);
            cairo_paint(cr);
        }
        cairo_restore(cr);

        // Selection / hover border
        if (it.selected) {
            roundedRectPath(cr, x + 1, y + 1, m_tileW - 2, m_tileH - 2, Radius);
            cairo_set_source_rgb(cr, 0x3A / 255.0, 0x7A / 255.0, 0x80 / 255.0);
            cairo_set_line_width(cr, 2.0);
            cairo_stroke(cr);
        } else if (static_cast<int>(idx) == m_hoverIndex) {
            roundedRectPath(cr, x + 0.5, y + 0.5, m_tileW - 1, m_tileH - 1, Radius);
            if (dark) cairo_set_source_rgb(cr, 0x6A / 255.0, 0x6A / 255.0, 0x6A / 255.0);
            else cairo_set_source_rgb(cr, 0xB0 / 255.0, 0xB0 / 255.0, 0xB0 / 255.0);
            cairo_set_line_width(cr, 1.0);
            cairo_stroke(cr);
        }

        // Optional top-right checkmark badge (active avatar)
        if (it.badge) {
            double cx = x + m_tileW - 16.0;
            double cy = y + 16.0;
            cairo_arc(cr, cx, cy, 11.0, 0, 2 * 3.14159265358979323846);
            cairo_set_source_rgb(cr, 0x3A / 255.0, 0x7A / 255.0, 0x80 / 255.0);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
            cairo_set_line_width(cr, 2.0);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
            cairo_move_to(cr, cx - 4.5, cy + 0.5);
            cairo_line_to(cr, cx - 1.2, cy + 3.8);
            cairo_line_to(cr, cx + 4.8, cy - 3.2);
            cairo_stroke(cr);
        }

        // Title & Subtitle
        int textW = std::max(10, m_tileW - 8);
        pango_layout_set_width(layout, textW * PANGO_SCALE);
        pango_layout_set_font_description(layout, font);
        pango_layout_set_text(layout, it.title.c_str(), -1);
        if (dark) cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        else cairo_set_source_rgb(cr, 0x1B / 255.0, 0x1B / 255.0, 0x1B / 255.0);
        cairo_move_to(cr, x + 4, y + m_tileH + 4);
        pango_cairo_show_layout(cr, layout);

        if (!it.subtitle.empty()) {
            pango_layout_set_font_description(layout, subFont);
            pango_layout_set_text(layout, it.subtitle.c_str(), -1);
            if (dark) cairo_set_source_rgb(cr, 0x9D / 255.0, 0x9D / 255.0, 0x9D / 255.0);
            else cairo_set_source_rgb(cr, 0x66 / 255.0, 0x66 / 255.0, 0x66 / 255.0);
            cairo_move_to(cr, x + 4, y + m_tileH + 22);
            pango_cairo_show_layout(cr, layout);
        }
    }

    pango_font_description_free(font);
    pango_font_description_free(subFont);
    g_object_unref(layout);
}
