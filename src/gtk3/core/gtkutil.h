#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GtkUtil {

// Strip Qt-style '&' shortcut markers (preserving '&&' as '&').
std::string stripAmpersand(std::string_view s);

// Style classes
void addClass(GtkWidget *w, const char *cls);
void removeClass(GtkWidget *w, const char *cls);
void setClass(GtkWidget *w, const char *cls, bool on);

// Clear all children from a GtkContainer
void clearContainer(GtkWidget *container);

// Message boxes (modal, centered on parent)
void infoBox(GtkWindow *parent, const std::string &title, const std::string &message);
void warningBox(GtkWindow *parent, const std::string &title, const std::string &message);
bool questionBox(GtkWindow *parent, const std::string &title, const std::string &message,
                 const std::string &yesLabel = "Yes", const std::string &noLabel = "No",
                 bool defaultYes = false);

// Simple single-line text input dialog
std::optional<std::string> inputBox(GtkWindow *parent, const std::string &title,
                                    const std::string &label, const std::string &initial = {},
                                    const std::string &placeholder = {}, int maxLength = 0);

// File & directory pickers
std::vector<std::string> openFilesDialog(GtkWindow *parent, const std::string &title,
                                         const std::string &filterName,
                                         const std::vector<std::string> &patterns);
std::string saveFileDialog(GtkWindow *parent, const std::string &title,
                           const std::string &suggestedName,
                           const std::string &filterName,
                           const std::vector<std::string> &patterns);
std::string selectFolderDialog(GtkWindow *parent, const std::string &title);

// Clipboard
void copyText(const std::string &text);

// Busy wait cursor helper (RAII)
class WaitCursor {
public:
    explicit WaitCursor(GtkWindow *window = nullptr);
    ~WaitCursor();
private:
    GdkWindow *m_gdkWin = nullptr;
};

// Convenience widget builders
GtkWidget *makeButton(const std::string &label, bool primary = false, int minWidth = -1);
GtkWidget *makeFlatIconButton(const std::string &text, const std::string &tooltip = {});
GtkWidget *makeLabel(const std::string &text, bool wrap = false, float xalign = 0.0f);
GtkWidget *makeSeparator(GtkOrientation orientation = GTK_ORIENTATION_HORIZONTAL);

// Attach an embedded resource icon to a GtkWindow
void setWindowIcon(GtkWindow *window, std::string_view resourcePath);

// Add menu item to a GtkMenu with callback
GtkWidget *addMenuItem(GtkWidget *menu, const std::string &label, std::function<void()> onActivate,
                       bool sensitive = true);
void addMenuSeparator(GtkWidget *menu);

// Popup context menu cleanly
void popupMenu(GtkWidget *menu, GdkEventButton *event = nullptr);

// Pump pending GTK events (used sparingly in tests or modal loops)
void processEvents();

// Set headful/headless test mode (suppresses blocking message boxes during unit tests)
void setHeadlessTestMode(bool on);
bool headlessTestMode();

} // namespace GtkUtil
