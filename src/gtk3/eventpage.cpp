#include "eventpage.h"
#include "account.h"
#include "evententrydialog.h"
#include "languages.h"
#include "settings.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"

#include <ctime>
#include <regex>
#include <sstream>

namespace {

constexpr int64_t MaxEvent = 64 * 1024;
constexpr int TimeoutMs = 8000;
constexpr int64_t DaySecs = 24 * 60 * 60;

bool safeHttpsLink(const std::string &text) {
    Util::Url u = Util::Url::parse(Util::trim(text));
    return u.valid && u.scheme == "https" && !u.host.empty();
}

std::string escapeMarkup(const std::string &s) {
    gchar *esc = g_markup_escape_text(s.c_str(), static_cast<gssize>(s.size()));
    std::string out = esc ? esc : "";
    g_free(esc);
    return out;
}

// Convert simple GitHub-flavored Markdown (no HTML) into safe Pango markup.
std::string markdownToPango(const std::string &md) {
    std::ostringstream out;
    bool first = true;
    for (const auto &rawLine : Util::split(md, '\n', false)) {
        if (!first) out << "\n";
        first = false;
        std::string line = rawLine;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string trimmed = Util::trim(line);

        // Headings (# .. ######) -> bold normal-sized text
        size_t hashes = 0;
        while (hashes < trimmed.size() && hashes < 6 && trimmed[hashes] == '#') ++hashes;
        if (hashes > 0 && hashes < trimmed.size() && trimmed[hashes] == ' ') {
            out << "\n<b>" << escapeMarkup(Util::trim(trimmed.substr(hashes + 1))) << "</b>";
            continue;
        }

        // Bullet list items
        if (Util::startsWith(trimmed, "- ") || Util::startsWith(trimmed, "* ")) {
            line = "\xE2\x80\xA2 " + trimmed.substr(2);
        }

        // Inline links [label](https://...), bold **text**, inline code `code`
        std::string rendered;
        size_t i = 0;
        while (i < line.size()) {
            if (line[i] == '[') {
                size_t closeBr = line.find("](", i + 1);
                if (closeBr != std::string::npos) {
                    size_t closePar = line.find(')', closeBr + 2);
                    if (closePar != std::string::npos) {
                        std::string label = line.substr(i + 1, closeBr - i - 1);
                        std::string href = line.substr(closeBr + 2, closePar - closeBr - 2);
                        if (safeHttpsLink(href)) {
                            rendered += "<a href=\"" + escapeMarkup(href) + "\">" + escapeMarkup(label) + "</a>";
                            i = closePar + 1;
                            continue;
                        }
                    }
                }
            }
            if (i + 1 < line.size() && line[i] == '*' && line[i + 1] == '*') {
                size_t endBold = line.find("**", i + 2);
                if (endBold != std::string::npos) {
                    rendered += "<b>" + escapeMarkup(line.substr(i + 2, endBold - i - 2)) + "</b>";
                    i = endBold + 2;
                    continue;
                }
            }
            if (line[i] == '`') {
                size_t endCode = line.find('`', i + 1);
                if (endCode != std::string::npos) {
                    rendered += "<tt>" + escapeMarkup(line.substr(i + 1, endCode - i - 1)) + "</tt>";
                    i = endCode + 1;
                    continue;
                }
            }
            // Escape single char
            rendered += escapeMarkup(std::string(1, line[i]));
            ++i;
        }
        out << rendered;
    }
    return out.str();
}

std::string formatEventDate(int64_t epochSecs) {
    std::time_t t = static_cast<std::time_t>(epochSecs);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%e %B %H:%M", &tm);
    return Util::trim(buf);
}

} // namespace

EventPage::EventPage() {
    m_root = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(m_root), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(m_root), GTK_SHADOW_NONE);
    GtkUtil::addClass(m_root, "transparent-bg");

    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_top(outer, 10);
    gtk_widget_set_margin_bottom(outer, 10);
    gtk_container_add(GTK_CONTAINER(m_root), outer);

    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(col, -1, -1);
    gtk_box_pack_start(GTK_BOX(outer), col, TRUE, TRUE, 0);

    m_titleLbl = GtkUtil::makeLabel("", true, 0.0f);
    GtkUtil::addClass(m_titleLbl, "event-title");
    gtk_label_set_max_width_chars(GTK_LABEL(m_titleLbl), 72);

    m_deadlineLbl = GtkUtil::makeLabel("", true, 0.0f);
    GtkUtil::addClass(m_deadlineLbl, "muted");
    gtk_widget_set_no_show_all(m_deadlineLbl, TRUE);

    GtkWidget *btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(btns, 4);
    gtk_widget_set_margin_bottom(btns, 4);
    m_sendBtn = GtkUtil::makeButton(I18n::tr("EventPage", "Send your map..."), true);
    m_threadBtn = GtkUtil::makeButton(I18n::tr("EventPage", "Open the thread"));
    gtk_widget_set_no_show_all(m_threadBtn, TRUE);
    gtk_box_pack_start(GTK_BOX(btns), m_sendBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btns), m_threadBtn, FALSE, FALSE, 0);

    m_textLbl = GtkUtil::makeLabel("", true, 0.0f);
    gtk_label_set_selectable(GTK_LABEL(m_textLbl), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(m_textLbl), 80);

    gtk_box_pack_start(GTK_BOX(col), m_titleLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(col), m_deadlineLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(col), btns, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(col), m_textLbl, FALSE, FALSE, 4);

    g_signal_connect(m_sendBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<EventPage *>(d)->sendEntry();
    }), this);

    g_signal_connect(m_threadBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<EventPage *>(d);
        if (safeHttpsLink(self->m_threadUrl)) Util::openExternalUrl(self->m_threadUrl);
    }), this);

    g_signal_connect(m_textLbl, "activate-link", G_CALLBACK(+[](GtkLabel *, gchar *uri, gpointer) -> gboolean {
        if (uri && safeHttpsLink(uri)) Util::openExternalUrl(uri);
        return TRUE;
    }), nullptr);

    m_langListenerId = Languages::addChangedListener([this]() { retranslate(); });
}

EventPage::~EventPage() {
    m_alive.reset();
    if (m_langListenerId) Languages::removeChangedListener(m_langListenerId);
}

GtkWindow *EventPage::parentWindow() const {
    GtkWidget *top = m_root ? gtk_widget_get_toplevel(m_root) : nullptr;
    return (top && GTK_IS_WINDOW(top)) ? GTK_WINDOW(top) : nullptr;
}

void EventPage::onShown() {
    updateDeadline();
    load();
}

void EventPage::load() {
    HttpRequest req;
    req.url = Settings::eventUrl();
    req.timeoutMs = TimeoutMs;
    req.maxResponseBytes = MaxEvent;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        if (res.status == 404) {
            present(nlohmann::json::object());
            return;
        }
        if (res.status != 200) return;
        auto obj = nlohmann::json::parse(res.body, nullptr, false);
        if (obj.is_object()) present(obj);
    });
}

void EventPage::present(const nlohmann::json &event) {
    std::string title = event.is_object() ? Util::trim(JsonUtil::get(event, "title", "")) : "";
    bool nowAvailable = !title.empty();
    m_event = nowAvailable ? event : nlohmann::json::object();

    if (nowAvailable) {
        gtk_label_set_text(GTK_LABEL(m_titleLbl), title.c_str());
        std::string md = JsonUtil::get(event, "text", "");
        std::string markup = markdownToPango(md);
        gtk_label_set_markup(GTK_LABEL(m_textLbl), markup.c_str());

        m_endsUtc = Util::parseIsoDateTime(JsonUtil::get(event, "ends", ""));
        m_threadUrl = Util::trim(JsonUtil::get(event, "link", ""));
        bool hasLink = safeHttpsLink(m_threadUrl);
        gtk_widget_set_visible(m_threadBtn, hasLink ? TRUE : FALSE);
        updateDeadline();
    }

    if (nowAvailable != m_available) {
        m_available = nowAvailable;
        if (onAvailableChanged) onAvailableChanged(m_available);
    }
}

bool EventPage::isOpen() const {
    if (!m_event.is_object() || m_event.empty()) return false;
    if (!JsonUtil::get(m_event, "open", true)) return false;
    if (m_endsUtc && Util::nowSec() >= *m_endsUtc) return false;
    return true;
}

void EventPage::updateDeadline() {
    bool openNow = isOpen();
    gtk_widget_set_sensitive(m_sendBtn, openNow ? TRUE : FALSE);
    if (!m_endsUtc) {
        gtk_widget_hide(m_deadlineLbl);
        return;
    }
    std::string dateStr = formatEventDate(*m_endsUtc);
    std::string text;
    if (!openNow) {
        text = I18n::fmt(I18n::tr("EventPage", "Entries closed %1"), dateStr);
    } else {
        int days = static_cast<int>((*m_endsUtc - Util::nowSec()) / DaySecs);
        if (days > 0) {
            text = I18n::fmt(I18n::trn("EventPage", "%n day(s) left, entries close %1", days), dateStr);
        } else {
            text = I18n::fmt(I18n::tr("EventPage", "Less than a day left, entries close %1"), dateStr);
        }
    }
    gtk_label_set_text(GTK_LABEL(m_deadlineLbl), text.c_str());
    gtk_widget_show(m_deadlineLbl);
}

void EventPage::sendEntry() {
    if (!isOpen()) return;
    if (Account::name().empty()) {
        if (GtkUtil::questionBox(
                parentWindow(),
                I18n::tr("EventPage", "Sign in to send a map"),
                I18n::tr("EventPage",
                         "Sending a map needs an OpenKogama account, so we know whose map it is.\n\n"
                         "Sign in or create a free account in your browser, then press Send your map again."),
                I18n::tr("EventPage", "Sign in"),
                I18n::tr("EventPage", "Cancel"), true)) {
            Util::openExternalUrl(Account::signInPage());
        }
        return;
    }
    EventEntryDialog dlg(parentWindow(), gtk_label_get_text(GTK_LABEL(m_titleLbl)), m_endsUtc);
    dlg.run();
}

void EventPage::retranslate() {
    gtk_button_set_label(GTK_BUTTON(m_sendBtn), I18n::tr("EventPage", "Send your map...").c_str());
    gtk_button_set_label(GTK_BUTTON(m_threadBtn), I18n::tr("EventPage", "Open the thread").c_str());
    updateDeadline();
}
