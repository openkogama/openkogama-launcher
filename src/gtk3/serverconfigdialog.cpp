#include "serverconfigdialog.h"
#include "paths.h"
#include "core/gtkutil.h"
#include "core/i18n.h"
#include "core/util.h"

#include <array>
#include <sstream>

namespace {

constexpr const char *StarterJson = R"({
  "title": "",
  "public": false,
  "joinMode": "play",
  "mixedClients": false,
  "clients": [],
  "admins": []
}
)";

constexpr std::array<const char *, 4> DisallowedKeys = {
    "httpPort", "photonPort", "publicUrl", "listenHost"
};

std::string withDefaults(const std::string &raw) {
    if (Util::trim(raw).empty()) return StarterJson;
    auto parsed = nlohmann::json::parse(raw, nullptr, false);
    if (!parsed.is_object()) return raw;

    bool changed = false;
    auto ensureKey = [&](const char *k, const nlohmann::json &def) {
        if (!parsed.contains(k)) {
            parsed[k] = def;
            changed = true;
        }
    };
    ensureKey("title", "");
    ensureKey("public", false);
    ensureKey("joinMode", "play");
    ensureKey("mixedClients", false);
    ensureKey("clients", nlohmann::json::array());
    ensureKey("admins", nlohmann::json::array());

    return changed ? (parsed.dump(2) + "\n") : raw;
}

int lineFromByteOffset(const std::string &text, size_t bytePos) {
    size_t pos = std::min(bytePos, text.size());
    if (pos < text.size() && (text[pos] == '}' || text[pos] == ']')) {
        size_t back = pos;
        while (back > 0 && std::isspace(static_cast<unsigned char>(text[back - 1]))) {
            --back;
        }
        if (back < pos && back > 0) pos = back;
    }
    int line = 1;
    for (size_t i = 0; i < text.size() && i < pos; ++i) {
        if (text[i] == '\n') ++line;
    }
    return line;
}

} // namespace

std::string ServerConfigDialog::filePath() {
    return Paths::serverData() + "/server.json";
}

nlohmann::json ServerConfigDialog::current() {
    bool ok = false;
    std::string raw = Util::readFile(filePath(), &ok);
    if (!ok || raw.empty()) return nlohmann::json::object();
    auto parsed = nlohmann::json::parse(raw, nullptr, false);
    return parsed.is_object() ? parsed : nlohmann::json::object();
}

std::vector<std::string> ServerConfigDialog::admins() {
    std::vector<std::string> out;
    auto cfg = current();
    if (cfg.contains("admins") && cfg["admins"].is_array()) {
        for (const auto &v : cfg["admins"]) {
            if (v.is_string()) {
                std::string s = Util::trim(v.get<std::string>());
                if (!s.empty()) out.push_back(s);
            }
        }
    }
    return out;
}

bool ServerConfigDialog::setAdmins(const std::vector<std::string> &list) {
    auto cfg = current();
    nlohmann::json arr = nlohmann::json::array();
    for (const auto &a : list) arr.push_back(a);
    cfg["admins"] = arr;
    return Util::writeFileAtomic(filePath(), cfg.dump(2) + "\n");
}

ServerConfigDialog::ServerConfigDialog(GtkWindow *parent) {
    m_dialog = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(m_dialog), I18n::tr("ServerConfigDialog", "Server settings").c_str());
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(m_dialog), parent);
    gtk_window_set_modal(GTK_WINDOW(m_dialog), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(m_dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(m_dialog), 520, 420);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_dialog), "/logo.png");

    GtkWidget *openFolderBtn = gtk_dialog_add_button(
        GTK_DIALOG(m_dialog), I18n::tr("ServerConfigDialog", "Open folder").c_str(), 100);
    gtk_dialog_add_button(GTK_DIALOG(m_dialog), I18n::tr("ServerConfigDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL);
    GtkWidget *saveBtn = gtk_dialog_add_button(
        GTK_DIALOG(m_dialog), I18n::tr("ServerConfigDialog", "Save").c_str(), GTK_RESPONSE_ACCEPT);
    GtkUtil::addClass(saveBtn, "primary");
    (void)openFolderBtn;

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(m_dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 10);

    GtkWidget *hint = gtk_label_new(nullptr);
    std::string hintMarkup =
        I18n::tr("ServerConfigDialog",
                 "The server.json of the server on this computer, which hosted worlds follow. Saving restarts the server.") +
        " <a href=\"https://github.com/openkogama/openkogama-server#launcher-servers\">" +
        I18n::tr("ServerConfigDialog", "All settings") + "</a>";
    gtk_label_set_markup(GTK_LABEL(hint), hintMarkup.c_str());
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_box_pack_start(GTK_BOX(content), hint, FALSE, FALSE, 0);

    GtkWidget *scrolled = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(scrolled, "bordered");
    m_textView = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(m_textView), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m_textView), GTK_WRAP_NONE);
    m_buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(m_textView));
    gtk_container_add(GTK_CONTAINER(scrolled), m_textView);
    gtk_box_pack_start(GTK_BOX(content), scrolled, TRUE, TRUE, 0);

    m_errorLabel = GtkUtil::makeLabel("", true, 0.0f);
    GtkUtil::addClass(m_errorLabel, "error-text");
    gtk_widget_set_no_show_all(m_errorLabel, TRUE);
    gtk_box_pack_start(GTK_BOX(content), m_errorLabel, FALSE, FALSE, 0);

    bool ok = false;
    std::string raw = Util::readFile(filePath(), &ok);
    setText(withDefaults(ok ? raw : ""));
}

ServerConfigDialog::~ServerConfigDialog() {
    if (m_dialog) gtk_widget_destroy(m_dialog);
}

std::string ServerConfigDialog::text() const {
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(m_buffer, &start, &end);
    gchar *s = gtk_text_buffer_get_text(m_buffer, &start, &end, FALSE);
    std::string out = s ? s : "";
    g_free(s);
    return out;
}

void ServerConfigDialog::setText(const std::string &t) {
    gtk_text_buffer_set_text(m_buffer, t.c_str(), static_cast<gint>(t.size()));
}

std::string ServerConfigDialog::errorText() const {
    return m_error;
}

bool ServerConfigDialog::save() {
    m_error.clear();
    gtk_widget_hide(m_errorLabel);

    std::string body = text();
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(body);
    } catch (const nlohmann::json::parse_error &e) {
        int line = lineFromByteOffset(body, e.byte > 0 ? e.byte - 1 : 0);
        m_error = "Line " + std::to_string(line) + ": " + e.what();
        gtk_label_set_text(GTK_LABEL(m_errorLabel), m_error.c_str());
        gtk_widget_show(m_errorLabel);
        return false;
    }

    if (!parsed.is_object()) {
        m_error = I18n::tr("ServerConfigDialog", "The settings have to be one { } object.");
        gtk_label_set_text(GTK_LABEL(m_errorLabel), m_error.c_str());
        gtk_widget_show(m_errorLabel);
        return false;
    }

    for (const char *forbidden : DisallowedKeys) {
        if (parsed.contains(forbidden)) {
            m_error = I18n::fmt(
                I18n::tr("ServerConfigDialog",
                         "Leave out %1, the launcher picks the ports and address of this server itself."),
                forbidden);
            gtk_label_set_text(GTK_LABEL(m_errorLabel), m_error.c_str());
            gtk_widget_show(m_errorLabel);
            return false;
        }
    }

    if (!body.empty() && body.back() != '\n') body.push_back('\n');
    if (!Util::writeFileAtomic(filePath(), body)) {
        m_error = I18n::tr("ServerConfigDialog", "Could not save server.json.");
        gtk_label_set_text(GTK_LABEL(m_errorLabel), m_error.c_str());
        gtk_widget_show(m_errorLabel);
        return false;
    }
    return true;
}

bool ServerConfigDialog::run() {
    gtk_widget_show_all(m_dialog);
    for (;;) {
        gint resp = gtk_dialog_run(GTK_DIALOG(m_dialog));
        if (resp == 100) {
            Util::openInFileManager(Paths::serverData());
            continue;
        }
        if (resp == GTK_RESPONSE_ACCEPT) {
            if (save()) return true;
            continue;
        }
        return false;
    }
}
