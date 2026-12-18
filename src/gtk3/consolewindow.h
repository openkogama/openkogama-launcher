#pragma once

#include <gtk/gtk.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class ConsoleWindow : public std::enable_shared_from_this<ConsoleWindow> {
public:
    explicit ConsoleWindow(const std::string &title);
    ~ConsoleWindow();

    void follow(const std::string &label, const std::string &path);
    void followNewest(const std::string &label, const std::string &directory, bool onlyNewLines = false);
    void note(const std::string &text);
    void gameFinished(int exitCode, bool crashed);

    void show();
    bool isVisible() const;

    std::function<void()> onCrashed;

private:
    struct Source {
        std::string label;
        std::string path;
        std::string directory;
        bool newest = false;
        bool onlyNewLines = false;
        int64_t offset = 0;
        std::string partial;
        GtkWidget *textView = nullptr;
        GtkTextBuffer *buffer = nullptr;
        GtkWidget *scrolled = nullptr;
        GtkWidget *tabLabel = nullptr;
        int lineCount = 0;
    };

    Source &addTab(const std::string &label);
    void pollAll();
    void pollSource(Source &src, size_t tabIdx);
    void appendLine(Source &src, size_t tabIdx, const std::string &line, bool checkCrash);
    void reportCrash(size_t tabIdx);
    void copyCurrent();

    GtkWidget *m_window = nullptr;
    GtkWidget *m_notebook = nullptr;
    std::vector<Source> m_sources;
    unsigned int m_timerId = 0;
    int64_t m_startedSec = 0;
    bool m_crashedReported = false;
    bool m_closed = false;
    std::shared_ptr<ConsoleWindow> m_selfKeepAlive;
};
