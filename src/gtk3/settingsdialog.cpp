#include "settingsdialog.h"
#include "account.h"
#include "clientpatches.h"
#include "discordpresence.h"
#include "gameruntime.h"
#include "languages.h"
#include "settings.h"
#include "theme.h"
#include "core/gtkutil.h"
#include "core/i18n.h"
#include "core/util.h"

SettingsDialog::SettingsDialog(GtkWindow *parent) {
    m_dialog = gtk_dialog_new_with_buttons(
        I18n::tr("SettingsDialog", "Settings").c_str(), parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("SettingsDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("SettingsDialog", "OK").c_str(), GTK_RESPONSE_OK,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(m_dialog), 460, -1);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_dialog), "/logo.png");
    GtkUtil::addClass(gtk_dialog_get_widget_for_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_OK), "primary");

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(m_dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 10);

    GtkWidget *tabs = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(content), tabs, TRUE, TRUE, 0);

    // Tab 0: General
    {
        GtkWidget *grid = gtk_grid_new();
        gtk_widget_set_margin_top(grid, 12);
        gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
        gtk_grid_set_column_spacing(GTK_GRID(grid), 12);

        int row = 0;
        // Account
        GtkWidget *accBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        m_accountLabel = GtkUtil::makeLabel("");
        m_accountBtn = GtkUtil::makeButton("");
        gtk_box_pack_start(GTK_BOX(accBox), m_accountLabel, TRUE, TRUE, 0);
        gtk_box_pack_end(GTK_BOX(accBox), m_accountBtn, FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Account:")), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), accBox, 1, row, 1, 1);
        ++row;

        // Nickname
        m_nicknameEntry = gtk_entry_new();
        gtk_entry_set_max_length(GTK_ENTRY(m_nicknameEntry), 20);
        gtk_entry_set_placeholder_text(GTK_ENTRY(m_nicknameEntry),
                                       I18n::tr("SettingsDialog", "Shown to other players").c_str());
        gtk_entry_set_text(GTK_ENTRY(m_nicknameEntry), Settings::nickname().c_str());
        gtk_widget_set_hexpand(m_nicknameEntry, TRUE);
        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Nickname:")), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), m_nicknameEntry, 1, row, 1, 1);
        ++row;

        // Discord
        m_discordCheck = gtk_check_button_new_with_label(I18n::tr("SettingsDialog", "Show what I'm playing").c_str());
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_discordCheck), Settings::discordPresence() ? TRUE : FALSE);
        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Discord:")), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), m_discordCheck, 1, row, 1, 1);
        ++row;

        // Language
        m_languageCombo = gtk_combo_box_text_new();
        m_initialLanguage = Settings::language();
        m_langCodes.push_back("");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_languageCombo),
                                       I18n::tr("SettingsDialog", "System").c_str());
        int langIdx = 0;
        for (const auto &code : Languages::available()) {
            m_langCodes.push_back(code);
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_languageCombo), Languages::nameOf(code).c_str());
            if (code == m_initialLanguage) langIdx = static_cast<int>(m_langCodes.size()) - 1;
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(m_languageCombo), langIdx);
        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Language:")), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), m_languageCombo, 1, row, 1, 1);
        ++row;

        // Style (Retro / Classic)
        m_styleCombo = gtk_combo_box_text_new();
        m_initialStyle = Theme::style();
        m_styleCodes = Theme::styles();
        int styleIdx = 0;
        for (size_t i = 0; i < m_styleCodes.size(); ++i) {
            std::string label = (m_styleCodes[i] == "retro")
                                    ? I18n::tr("SettingsDialog", "Retro")
                                    : I18n::tr("SettingsDialog", "Classic");
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_styleCombo), label.c_str());
            if (m_styleCodes[i] == m_initialStyle) styleIdx = static_cast<int>(i);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(m_styleCombo), styleIdx);
        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Style:")), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), m_styleCombo, 1, row, 1, 1);
        ++row;

        // Theme
        m_themeCombo = gtk_combo_box_text_new();
        m_initialTheme = Settings::theme();
        m_themeCodes = {"", "light", "dark"};
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_themeCombo), I18n::tr("SettingsDialog", "System").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_themeCombo), I18n::tr("SettingsDialog", "Light").c_str());
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_themeCombo), I18n::tr("SettingsDialog", "Dark").c_str());
        int themeIdx = m_initialTheme == "light" ? 1 : (m_initialTheme == "dark" ? 2 : 0);
        gtk_combo_box_set_active(GTK_COMBO_BOX(m_themeCombo), themeIdx);
        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Theme:")), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), m_themeCombo, 1, row, 1, 1);
        ++row;

        auto lockTheme = +[](GtkComboBox *, gpointer data) {
            auto *self = static_cast<SettingsDialog *>(data);
            int si = gtk_combo_box_get_active(GTK_COMBO_BOX(self->m_styleCombo));
            std::string st = (si >= 0 && static_cast<size_t>(si) < self->m_styleCodes.size())
                                 ? self->m_styleCodes[static_cast<size_t>(si)]
                                 : "retro";
            gtk_widget_set_sensitive(self->m_themeCombo, Theme::alwaysDark(st) ? FALSE : TRUE);
        };
        g_signal_connect(m_styleCombo, "changed", G_CALLBACK(lockTheme), this);
        lockTheme(GTK_COMBO_BOX(m_styleCombo), this);

        // Runtime (GE-Proton / System Wine)
        GtkWidget *protonBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        m_protonCombo = gtk_combo_box_text_new();
        m_installProtonBtn = GtkUtil::makeButton(I18n::tr("SettingsDialog", "Install latest..."));
        gtk_box_pack_start(GTK_BOX(protonBox), m_protonCombo, TRUE, TRUE, 0);
        gtk_box_pack_end(GTK_BOX(protonBox), m_installProtonBtn, FALSE, FALSE, 0);
        refreshProtons(Settings::protonPath());
        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Runtime:")), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), protonBox, 1, row, 1, 1);
        ++row;

        // Ask map client version
        m_askMapClientCheck = gtk_check_button_new_with_label(
            I18n::tr("SettingsDialog", "Ask to download a matching KoGaMa client when adding archived maps").c_str());
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_askMapClientCheck),
                                     Settings::askMapClientVersion() ? TRUE : FALSE);
        gtk_grid_attach(GTK_GRID(grid), m_askMapClientCheck, 1, row, 1, 1);

        gtk_notebook_append_page(GTK_NOTEBOOK(tabs), grid,
                                 gtk_label_new(I18n::tr("SettingsDialog", "General").c_str()));
    }

    // Tab 1: Console
    {
        GtkWidget *grid = gtk_grid_new();
        gtk_widget_set_margin_top(grid, 12);
        gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
        gtk_grid_set_column_spacing(GTK_GRID(grid), 12);

        m_consoleLaunchCheck = gtk_check_button_new_with_label(
            I18n::tr("SettingsDialog", "When a game starts").c_str());
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_consoleLaunchCheck),
                                     Settings::consoleOnLaunch() ? TRUE : FALSE);
        m_consoleCrashCheck = gtk_check_button_new_with_label(
            I18n::tr("SettingsDialog", "When a game crashes").c_str());
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_consoleCrashCheck),
                                     Settings::consoleOnCrash() ? TRUE : FALSE);

        gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("SettingsDialog", "Show the console:")), 0, 0, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), m_consoleLaunchCheck, 1, 0, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), m_consoleCrashCheck, 1, 1, 1, 1);

        gtk_notebook_append_page(GTK_NOTEBOOK(tabs), grid,
                                 gtk_label_new(I18n::tr("SettingsDialog", "Console").c_str()));
    }

    // Tab 2: Client patches
    {
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_margin_top(box, 12);
        for (const auto &p : ClientPatches::all()) {
            GtkWidget *cb = gtk_check_button_new_with_label(p.name.c_str());
            gtk_widget_set_tooltip_text(cb, p.description.c_str());
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cb), Settings::clientPatch(p.id) ? TRUE : FALSE);
            gtk_box_pack_start(GTK_BOX(box), cb, FALSE, FALSE, 0);
            m_patchChecks.emplace_back(p.id, cb);
        }
        gtk_notebook_append_page(GTK_NOTEBOOK(tabs), box,
                                 gtk_label_new(I18n::tr("SettingsDialog", "Client patches").c_str()));
    }

    g_signal_connect(m_accountBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        auto *self = static_cast<SettingsDialog *>(data);
        if (!Account::name().empty()) {
            Account::signOut();
        } else {
            Util::openExternalUrl(Account::signInPage());
            gtk_label_set_text(GTK_LABEL(self->m_accountLabel),
                               I18n::tr("SettingsDialog", "Finish in your browser").c_str());
        }
    }), this);

    g_signal_connect(m_installProtonBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        auto *self = static_cast<SettingsDialog *>(data);
        std::string installed;
        GameRuntime::installProton(GTK_WINDOW(self->m_dialog), &installed);
        self->refreshProtons(installed.empty() ? Settings::protonPath() : installed);
    }), this);

    m_accountListenerId = Account::addChangedListener([this]() { refreshAccount(); });
    refreshAccount();
}

SettingsDialog::~SettingsDialog() {
    if (m_accountListenerId) Account::removeChangedListener(m_accountListenerId);
    if (m_dialog) gtk_widget_destroy(m_dialog);
}

void SettingsDialog::refreshAccount() {
    std::string user = Account::name();
    if (user.empty()) {
        gtk_label_set_text(GTK_LABEL(m_accountLabel), I18n::tr("SettingsDialog", "Not signed in").c_str());
        gtk_button_set_label(GTK_BUTTON(m_accountBtn), I18n::tr("SettingsDialog", "Sign in...").c_str());
    } else {
        gtk_label_set_text(GTK_LABEL(m_accountLabel), user.c_str());
        gtk_button_set_label(GTK_BUTTON(m_accountBtn), I18n::tr("SettingsDialog", "Sign out").c_str());
    }
}

void SettingsDialog::refreshProtons(const std::string &selectPath) {
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(m_protonCombo));
    m_protonPaths.clear();
    m_protonPaths.push_back("");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_protonCombo),
                                   I18n::tr("SettingsDialog", "Automatic (newest GE-Proton)").c_str());
    int activeIdx = 0;
    if (GameRuntime::systemWineFound() || selectPath == "wine") {
        m_protonPaths.push_back("wine");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_protonCombo),
                                       I18n::tr("SettingsDialog", "System Wine").c_str());
        if (selectPath == "wine") activeIdx = static_cast<int>(m_protonPaths.size()) - 1;
    }
    for (const auto &b : GameRuntime::installedProtons()) {
        m_protonPaths.push_back(b.path);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m_protonCombo), b.name.c_str());
        if (b.path == selectPath) activeIdx = static_cast<int>(m_protonPaths.size()) - 1;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(m_protonCombo), activeIdx);
}

void SettingsDialog::saveAll() {
    Settings::setNickname(Util::trim(gtk_entry_get_text(GTK_ENTRY(m_nicknameEntry))));
    Settings::setDiscordPresence(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_discordCheck)) != FALSE);
    Settings::setAskMapClientVersion(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_askMapClientCheck)) != FALSE);
    Settings::setConsoleOnLaunch(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_consoleLaunchCheck)) != FALSE);
    Settings::setConsoleOnCrash(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m_consoleCrashCheck)) != FALSE);

    int protonIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_protonCombo));
    if (protonIdx >= 0 && static_cast<size_t>(protonIdx) < m_protonPaths.size()) {
        Settings::setProtonPath(m_protonPaths[static_cast<size_t>(protonIdx)]);
    }

    for (const auto &[id, cb] : m_patchChecks) {
        Settings::setClientPatch(id, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(cb)) != FALSE);
    }

    int langIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_languageCombo));
    std::string chosenLang = (langIdx >= 0 && static_cast<size_t>(langIdx) < m_langCodes.size())
                                 ? m_langCodes[static_cast<size_t>(langIdx)]
                                 : "";
    if (chosenLang != m_initialLanguage) {
        Settings::setLanguage(chosenLang);
        Languages::reload();
    }

    int styleIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_styleCombo));
    std::string chosenStyle = (styleIdx >= 0 && static_cast<size_t>(styleIdx) < m_styleCodes.size())
                                  ? m_styleCodes[static_cast<size_t>(styleIdx)]
                                  : "retro";
    int themeIdx = gtk_combo_box_get_active(GTK_COMBO_BOX(m_themeCombo));
    std::string chosenTheme = (themeIdx >= 0 && static_cast<size_t>(themeIdx) < m_themeCodes.size())
                                  ? m_themeCodes[static_cast<size_t>(themeIdx)]
                                  : "";
    if (chosenStyle != m_initialStyle || chosenTheme != m_initialTheme) {
        Settings::setStyle(chosenStyle);
        Settings::setTheme(chosenTheme);
        Theme::use(chosenStyle, chosenTheme);
    }

    DiscordPresence::refresh();
}

bool SettingsDialog::run() {
    gtk_widget_show_all(m_dialog);
    if (gtk_dialog_run(GTK_DIALOG(m_dialog)) == GTK_RESPONSE_OK) {
        saveAll();
        return true;
    }
    return false;
}
