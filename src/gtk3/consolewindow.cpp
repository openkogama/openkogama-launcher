#include "consolewindow.h"
#include "theme.h"
#include "core/gtkutil.h"
#include "core/i18n.h"
#include "core/util.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {

constexpr int MaxBlocks = 20000;
constexpr int QuickExitSecs = 15;

std::string newestFileIn(const std::string &dir, int64_t minMtimeSec) {
    std::string best;
    int64_t bestTime = minMtimeSec - 1;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        int64_t mt = Util::fileMtimeSec(entry.path().string());
        if (mt >= minMtimeSec && mt > bestTime) {
            bestTime = mt;
            best = entry.path().string();
        }
    }
    return best;
}

} // namespace

ConsoleWindow::ConsoleWindow(const std::string &title) : m_startedSec(Util::nowSec()) {
    m_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(m_window), title.c_str());
    gtk_window_set_default_size(GTK_WINDOW(m_window), 560, 760);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_window), "/logo.png");

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(root), 10);
    gtk_container_add(GTK_CONTAINER(m_window), root);

    m_notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(root), m_notebook, TRUE, TRUE, 0);

    GtkWidget *btnBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *copyBtn = GtkUtil::makeButton(I18n::tr("ConsoleWindow", "Copy"));
    GtkWidget *closeBtn = GtkUtil::makeButton(I18n::tr("ConsoleWindow", "Close"));
    gtk_box_pack_end(GTK_BOX(btnBar), closeBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(btnBar), copyBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), btnBar, FALSE, FALSE, 0);

    g_signal_connect(copyBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        static_cast<ConsoleWindow *>(data)->copyCurrent();
    }), this);

    g_signal_connect(closeBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        auto *self = static_cast<ConsoleWindow *>(data);
        if (self->m_window) gtk_widget_destroy(self->m_window);
    }), this);

    g_signal_connect(m_window, "destroy", G_CALLBACK(+[](GtkWidget *, gpointer data) {
        auto *self = static_cast<ConsoleWindow *>(data);
        self->m_closed = true;
        self->m_window = nullptr;
        Util::cancelTimer(self->m_timerId);
        self->m_selfKeepAlive.reset();
    }), this);

    m_timerId = Util::addRepeatingTimerMs(250, [this]() {
        if (m_closed) return false;
        pollAll();
        return true;
    });
}

ConsoleWindow::~ConsoleWindow() {
    Util::cancelTimer(m_timerId);
    if (m_window) {
        GtkWidget *w = m_window;
        m_window = nullptr;
        gtk_widget_destroy(w);
    }
}

ConsoleWindow::Source &ConsoleWindow::addTab(const std::string &label) {
    Source src;
    src.label = label;
    src.scrolled = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(src.scrolled, "bordered");
    src.textView = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(src.textView), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(src.textView), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(src.textView), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(src.textView), TRUE);

    src.buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(src.textView));
    gtk_text_buffer_create_tag(src.buffer, "error", "foreground",
                               Theme::dark() ? "#e06c75" : "#c0392b", nullptr);
    gtk_text_buffer_create_tag(src.buffer, "warning", "foreground",
                               Theme::dark() ? "#e5c07b" : "#9a6700", nullptr);

    gtk_container_add(GTK_CONTAINER(src.scrolled), src.textView);
    src.tabLabel = gtk_label_new(label.c_str());
    gtk_notebook_append_page(GTK_NOTEBOOK(m_notebook), src.scrolled, src.tabLabel);
    gtk_widget_show_all(src.scrolled);

    m_sources.push_back(std::move(src));
    return m_sources.back();
}

void ConsoleWindow::follow(const std::string &label, const std::string &path) {
    auto &src = addTab(label);
    src.path = path;
}

void ConsoleWindow::followNewest(const std::string &label, const std::string &directory, bool onlyNewLines) {
    auto &src = addTab(label);
    src.directory = directory;
    src.newest = true;
    src.onlyNewLines = onlyNewLines;
    if (onlyNewLines) {
        std::string existing = newestFileIn(directory, 0);
        if (!existing.empty()) {
            src.path = existing;
            src.offset = std::max<int64_t>(0, Util::fileSize(existing));
        }
    }
}

void ConsoleWindow::note(const std::string &text) {
    if (m_sources.empty() || text.empty()) return;
    appendLine(m_sources[0], 0, "[launcher] " + text, false);
}

void ConsoleWindow::show() {
    if (m_closed || !m_window) return;
    m_selfKeepAlive = shared_from_this();
    gtk_widget_show_all(m_window);
    gtk_window_present(GTK_WINDOW(m_window));
}

bool ConsoleWindow::isVisible() const {
    return !m_closed && m_window && gtk_widget_get_visible(m_window);
}

void ConsoleWindow::pollAll() {
    for (size_t i = 0; i < m_sources.size(); ++i) {
        pollSource(m_sources[i], i);
    }
}

void ConsoleWindow::pollSource(Source &src, size_t tabIdx) {
    if (src.newest && src.path.empty()) {
        src.path = newestFileIn(src.directory, m_startedSec);
        src.offset = 0;
    }
    if (src.path.empty()) return;

    int64_t sz = Util::fileSize(src.path);
    if (sz < 0) return;
    if (sz < src.offset) {
        src.offset = 0;
        src.partial.clear();
    }
    if (sz == src.offset) return;

    std::ifstream f(src.path, std::ios::binary);
    if (!f) return;
    f.seekg(src.offset);
    std::string chunk(static_cast<size_t>(sz - src.offset), '\0');
    f.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    std::streamsize got = f.gcount();
    if (got <= 0) return;
    src.offset += got;
    chunk.resize(static_cast<size_t>(got));

    src.partial.append(chunk);
    size_t pos = 0;
    while ((pos = src.partial.find('\n')) != std::string::npos) {
        std::string line = src.partial.substr(0, pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        src.partial.erase(0, pos + 1);
        appendLine(src, tabIdx, line, true);
    }
}

void ConsoleWindow::appendLine(Source &src, size_t tabIdx, const std::string &line, bool checkCrash) {
    if (!src.buffer) return;

    GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(src.scrolled));
    bool atBottom = true;
    if (vadj) {
        double val = gtk_adjustment_get_value(vadj);
        double upper = gtk_adjustment_get_upper(vadj);
        double page = gtk_adjustment_get_page_size(vadj);
        atBottom = (upper - page - val) <= 12.0;
    }

    std::string validLine = line;
    if (!g_utf8_validate(validLine.data(), static_cast<gssize>(validLine.size()), nullptr)) {
        gchar *fixed = g_utf8_make_valid(validLine.data(), static_cast<gssize>(validLine.size()));
        validLine = fixed ? fixed : "";
        g_free(fixed);
    }
    validLine.push_back('\n');

    bool isCrashLine = Util::containsI(validLine, "Crash!!!") ||
                       Util::containsI(validLine, "fatal content error");
    bool isErr = isCrashLine || Util::containsI(validLine, "exception") ||
                 Util::containsI(validLine, "error");
    bool isWarn = !isErr && Util::containsI(validLine, "warning");

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(src.buffer, &end);
    if (isErr) {
        gtk_text_buffer_insert_with_tags_by_name(src.buffer, &end, validLine.c_str(),
                                                 static_cast<gint>(validLine.size()), "error", nullptr);
    } else if (isWarn) {
        gtk_text_buffer_insert_with_tags_by_name(src.buffer, &end, validLine.c_str(),
                                                 static_cast<gint>(validLine.size()), "warning", nullptr);
    } else {
        gtk_text_buffer_insert(src.buffer, &end, validLine.c_str(), static_cast<gint>(validLine.size()));
    }

    src.lineCount++;
    if (src.lineCount > MaxBlocks) {
        GtkTextIter start, cut;
        gtk_text_buffer_get_start_iter(src.buffer, &start);
        gtk_text_buffer_get_iter_at_line(src.buffer, &cut, src.lineCount - MaxBlocks);
        gtk_text_buffer_delete(src.buffer, &start, &cut);
        src.lineCount = MaxBlocks;
    }

    if (atBottom) {
        gtk_text_buffer_get_end_iter(src.buffer, &end);
        gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(src.textView), &end, 0.0, FALSE, 0.0, 1.0);
    }

    if (checkCrash && isCrashLine) {
        reportCrash(tabIdx);
    }
}

void ConsoleWindow::reportCrash(size_t tabIdx) {
    if (tabIdx < m_sources.size() && m_sources[tabIdx].tabLabel) {
        std::string color = Theme::dark() ? "#e06c75" : "#c0392b";
        char *escaped = g_markup_escape_text(m_sources[tabIdx].label.c_str(), -1);
        std::string markup = "<span foreground=\"" + color + "\">" + std::string(escaped) + "</span>";
        g_free(escaped);
        gtk_label_set_markup(GTK_LABEL(m_sources[tabIdx].tabLabel), markup.c_str());
        gtk_notebook_set_current_page(GTK_NOTEBOOK(m_notebook), static_cast<gint>(tabIdx));
    }
    if (!m_crashedReported) {
        m_crashedReported = true;
        if (onCrashed) onCrashed();
    }
}

void ConsoleWindow::gameFinished(int exitCode, bool crashed) {
    pollAll();
    Util::cancelTimer(m_timerId);

    int64_t ranSecs = Util::nowSec() - m_startedSec;
    note(I18n::fmt(I18n::tr("ConsoleWindow", "game exited with code %1"), std::to_string(exitCode)));
    if (!crashed && exitCode == 0 && ranSecs < QuickExitSecs) {
        note(I18n::tr("ConsoleWindow", "The game closed very quickly. Check the logs above for details."));
    }
    if (crashed || exitCode != 0 || ranSecs < QuickExitSecs) {
        reportCrash(0);
    }
    if (!isVisible()) {
        if (m_window) gtk_widget_destroy(m_window);
    }
}

void ConsoleWindow::copyCurrent() {
    int page = gtk_notebook_get_current_page(GTK_NOTEBOOK(m_notebook));
    if (page < 0 || static_cast<size_t>(page) >= m_sources.size()) return;
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(m_sources[static_cast<size_t>(page)].buffer, &start, &end);
    gchar *text = gtk_text_buffer_get_text(m_sources[static_cast<size_t>(page)].buffer, &start, &end, FALSE);
    if (text) {
        GtkUtil::copyText(text);
        g_free(text);
    }
}
