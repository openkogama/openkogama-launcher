#pragma once

#include <gtk/gtk.h>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

class ServerConfigDialog {
public:
    explicit ServerConfigDialog(GtkWindow *parent = nullptr);
    ~ServerConfigDialog();

    bool run();

    // Testable helpers matching original Qt API
    std::string text() const;
    void setText(const std::string &text);
    bool save();
    std::string errorText() const;

    static std::string filePath();
    static nlohmann::json current();
    static std::vector<std::string> admins();
    static bool setAdmins(const std::vector<std::string> &admins);

private:
    GtkWidget *m_dialog = nullptr;
    GtkWidget *m_textView = nullptr;
    GtkTextBuffer *m_buffer = nullptr;
    GtkWidget *m_errorLabel = nullptr;
    std::string m_error;
};
