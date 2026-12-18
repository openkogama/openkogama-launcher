#include "core/gtkutil.h"
#include "core/imageutil.h"

namespace {

bool g_headlessTestMode = false;

} // namespace

namespace GtkUtil {

std::string stripAmpersand(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (i + 1 < s.size() && s[i + 1] == '&') {
                out.push_back('&');
                ++i;
            }
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

void addClass(GtkWidget *w, const char *cls) {
    if (w && cls) gtk_style_context_add_class(gtk_widget_get_style_context(w), cls);
}

void removeClass(GtkWidget *w, const char *cls) {
    if (w && cls) gtk_style_context_remove_class(gtk_widget_get_style_context(w), cls);
}

void setClass(GtkWidget *w, const char *cls, bool on) {
    if (on) addClass(w, cls);
    else removeClass(w, cls);
}

void clearContainer(GtkWidget *container) {
    if (!container) return;
    GList *children = gtk_container_get_children(GTK_CONTAINER(container));
    for (GList *it = children; it != nullptr; it = it->next) {
        gtk_widget_destroy(GTK_WIDGET(it->data));
    }
    g_list_free(children);
}

void infoBox(GtkWindow *parent, const std::string &title, const std::string &message) {
    if (g_headlessTestMode) return;
    GtkWidget *dlg = gtk_message_dialog_new(
        parent, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", message.c_str());
    gtk_window_set_title(GTK_WINDOW(dlg), title.c_str());
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

void warningBox(GtkWindow *parent, const std::string &title, const std::string &message) {
    if (g_headlessTestMode) return;
    GtkWidget *dlg = gtk_message_dialog_new(
        parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s", message.c_str());
    gtk_window_set_title(GTK_WINDOW(dlg), title.c_str());
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

bool questionBox(GtkWindow *parent, const std::string &title, const std::string &message,
                 const std::string &yesLabel, const std::string &noLabel, bool defaultYes) {
    if (g_headlessTestMode) return defaultYes;
    GtkWidget *dlg = gtk_message_dialog_new(
        parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", message.c_str());
    gtk_window_set_title(GTK_WINDOW(dlg), title.c_str());
    gtk_dialog_add_button(GTK_DIALOG(dlg), noLabel.c_str(), GTK_RESPONSE_NO);
    GtkWidget *yesBtn = gtk_dialog_add_button(GTK_DIALOG(dlg), yesLabel.c_str(), GTK_RESPONSE_YES);
    addClass(yesBtn, "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), defaultYes ? GTK_RESPONSE_YES : GTK_RESPONSE_NO);
    gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    return resp == GTK_RESPONSE_YES;
}

std::optional<std::string> inputBox(GtkWindow *parent, const std::string &title,
                                    const std::string &label, const std::string &initial,
                                    const std::string &placeholder, int maxLength) {
    if (g_headlessTestMode) return std::nullopt;
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        title.c_str(), parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        "Cancel", GTK_RESPONSE_CANCEL,
        "OK", GTK_RESPONSE_OK,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 360, -1);
    GtkWidget *okBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    addClass(okBtn, "primary");
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 8);

    GtkWidget *lbl = makeLabel(label, true, 0.0f);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), initial.c_str());
    if (!placeholder.empty()) gtk_entry_set_placeholder_text(GTK_ENTRY(entry), placeholder.c_str());
    if (maxLength > 0) gtk_entry_set_max_length(GTK_ENTRY(entry), maxLength);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);

    gtk_box_pack_start(GTK_BOX(content), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), entry, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(entry);

    gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
    std::optional<std::string> out;
    if (resp == GTK_RESPONSE_OK) {
        out = gtk_entry_get_text(GTK_ENTRY(entry));
    }
    gtk_widget_destroy(dlg);
    return out;
}

std::vector<std::string> openFilesDialog(GtkWindow *parent, const std::string &title,
                                         const std::string &filterName,
                                         const std::vector<std::string> &patterns) {
    std::vector<std::string> files;
    if (g_headlessTestMode) return files;
    GtkWidget *dlg = gtk_file_chooser_dialog_new(
        title.c_str(), parent, GTK_FILE_CHOOSER_ACTION_OPEN,
        "Cancel", GTK_RESPONSE_CANCEL,
        "Open", GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dlg), TRUE);
    if (!patterns.empty()) {
        GtkFileFilter *filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, filterName.c_str());
        for (const auto &pat : patterns) gtk_file_filter_add_pattern(filter, pat.c_str());
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), filter);
    }
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        GSList *list = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dlg));
        for (GSList *it = list; it != nullptr; it = it->next) {
            files.emplace_back(static_cast<const char *>(it->data));
            g_free(it->data);
        }
        g_slist_free(list);
    }
    gtk_widget_destroy(dlg);
    return files;
}

std::string saveFileDialog(GtkWindow *parent, const std::string &title,
                           const std::string &suggestedName,
                           const std::string &filterName,
                           const std::vector<std::string> &patterns) {
    if (g_headlessTestMode) return {};
    GtkWidget *dlg = gtk_file_chooser_dialog_new(
        title.c_str(), parent, GTK_FILE_CHOOSER_ACTION_SAVE,
        "Cancel", GTK_RESPONSE_CANCEL,
        "Save", GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
    if (!suggestedName.empty()) {
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), suggestedName.c_str());
    }
    if (!patterns.empty()) {
        GtkFileFilter *filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, filterName.c_str());
        for (const auto &pat : patterns) gtk_file_filter_add_pattern(filter, pat.c_str());
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), filter);
    }
    std::string out;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (path) {
            out = path;
            g_free(path);
        }
    }
    gtk_widget_destroy(dlg);
    return out;
}

std::string selectFolderDialog(GtkWindow *parent, const std::string &title) {
    if (g_headlessTestMode) return {};
    GtkWidget *dlg = gtk_file_chooser_dialog_new(
        title.c_str(), parent, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        "Cancel", GTK_RESPONSE_CANCEL,
        "Select", GTK_RESPONSE_ACCEPT,
        nullptr);
    std::string out;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (path) {
            out = path;
            g_free(path);
        }
    }
    gtk_widget_destroy(dlg);
    return out;
}

void copyText(const std::string &text) {
    GdkDisplay *display = gdk_display_get_default();
    if (!display) return;
    GtkClipboard *cb = gtk_clipboard_get_for_display(display, GDK_SELECTION_CLIPBOARD);
    if (cb) {
        gtk_clipboard_set_text(cb, text.c_str(), static_cast<gint>(text.size()));
        gtk_clipboard_store(cb);
    }
}

WaitCursor::WaitCursor(GtkWindow *window) {
    if (window && gtk_widget_get_realized(GTK_WIDGET(window))) {
        m_gdkWin = gtk_widget_get_window(GTK_WIDGET(window));
        if (m_gdkWin) {
            GdkDisplay *disp = gdk_window_get_display(m_gdkWin);
            GdkCursor *cur = gdk_cursor_new_from_name(disp, "wait");
            gdk_window_set_cursor(m_gdkWin, cur);
            if (cur) g_object_unref(cur);
            gdk_display_flush(disp);
        }
    }
}

WaitCursor::~WaitCursor() {
    if (m_gdkWin) {
        gdk_window_set_cursor(m_gdkWin, nullptr);
        gdk_display_flush(gdk_window_get_display(m_gdkWin));
    }
}

GtkWidget *makeButton(const std::string &label, bool primary, int minWidth) {
    std::string clean = stripAmpersand(label);
    GtkWidget *btn = gtk_button_new_with_label(clean.c_str());
    if (primary) addClass(btn, "primary");
    if (minWidth > 0) gtk_widget_set_size_request(btn, minWidth, -1);
    return btn;
}

GtkWidget *makeFlatIconButton(const std::string &text, const std::string &tooltip) {
    GtkWidget *btn = gtk_button_new_with_label(text.c_str());
    addClass(btn, "flat-icon");
    gtk_widget_set_size_request(btn, 26, 26);
    if (!tooltip.empty()) gtk_widget_set_tooltip_text(btn, tooltip.c_str());
    return btn;
}

GtkWidget *makeLabel(const std::string &text, bool wrap, float xalign) {
    GtkWidget *lbl = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(lbl), xalign);
    if (wrap) {
        gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
        gtk_label_set_line_wrap_mode(GTK_LABEL(lbl), PANGO_WRAP_WORD_CHAR);
    }
    return lbl;
}

GtkWidget *makeSeparator(GtkOrientation orientation) {
    return gtk_separator_new(orientation);
}

void setWindowIcon(GtkWindow *window, std::string_view resourcePath) {
    if (!window) return;
    PixbufPtr pb = ImageUtil::fromResource(resourcePath);
    if (pb) gtk_window_set_icon(window, pb.get());
}

GtkWidget *addMenuItem(GtkWidget *menu, const std::string &label, std::function<void()> onActivate,
                       bool sensitive) {
    std::string clean = stripAmpersand(label);
    GtkWidget *item = gtk_menu_item_new_with_label(clean.c_str());
    gtk_widget_set_sensitive(item, sensitive ? TRUE : FALSE);
    if (onActivate) {
        auto *cb = new std::function<void()>(std::move(onActivate));
        g_signal_connect_data(
            item, "activate",
            G_CALLBACK(+[](GtkMenuItem *, gpointer data) {
                (*static_cast<std::function<void()> *>(data))();
            }),
            cb,
            [](gpointer data, GClosure *) { delete static_cast<std::function<void()> *>(data); },
            static_cast<GConnectFlags>(0));
    }
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    return item;
}

void addMenuSeparator(GtkWidget *menu) {
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
}

void popupMenu(GtkWidget *menu, GdkEventButton *event) {
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<const GdkEvent *>(event));
}

void processEvents() {
    GMainContext *ctx = g_main_context_default();
    while (g_main_context_iteration(ctx, FALSE)) {}
}

void setHeadlessTestMode(bool on) { g_headlessTestMode = on; }
bool headlessTestMode() { return g_headlessTestMode; }

} // namespace GtkUtil
