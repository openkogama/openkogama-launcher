#pragma once

#include <gtk/gtk.h>

#include <string>
#include <utility>
#include <vector>

class SettingsDialog {
public:
    explicit SettingsDialog(GtkWindow *parent);
    ~SettingsDialog();

    bool run();

private:
    void refreshAccount();
    void refreshProtons(const std::string &selectPath);
    void saveAll();

    GtkWidget *m_dialog = nullptr;
    GtkWidget *m_accountLabel = nullptr;
    GtkWidget *m_accountBtn = nullptr;
    GtkWidget *m_nicknameEntry = nullptr;
    GtkWidget *m_discordCheck = nullptr;
    GtkWidget *m_languageCombo = nullptr;
    GtkWidget *m_styleCombo = nullptr;
    GtkWidget *m_themeCombo = nullptr;
    GtkWidget *m_protonCombo = nullptr;
    GtkWidget *m_installProtonBtn = nullptr;
    GtkWidget *m_askMapClientCheck = nullptr;
    GtkWidget *m_consoleLaunchCheck = nullptr;
    GtkWidget *m_consoleCrashCheck = nullptr;

    std::vector<std::string> m_langCodes;
    std::vector<std::string> m_styleCodes;
    std::vector<std::string> m_themeCodes;
    std::vector<std::string> m_protonPaths;
    std::vector<std::pair<std::string, GtkWidget *>> m_patchChecks;

    std::string m_initialLanguage;
    std::string m_initialStyle;
    std::string m_initialTheme;
    int m_accountListenerId = 0;
};
