#include "archivepage.h"
#include "languages.h"
#include "theme.h"
#include "core/gtkutil.h"
#include "core/i18n.h"

namespace {

constexpr std::array<const char *, 4> KindIcons = {"gamepad", "user", "cube", "sword"};
constexpr std::array<const char *, 4> StackNames = {"maps", "avatars", "models", "items"};

} // namespace

ArchivePage::ArchivePage() {
    m_root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(m_root, 8);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkUtil::addClass(bar, "subtab-bar");
    gtk_box_pack_start(GTK_BOX(m_root), bar, FALSE, FALSE, 0);

    m_stack = gtk_stack_new();
    gtk_box_pack_start(GTK_BOX(m_root), m_stack, TRUE, TRUE, 0);

    const std::array<ArchiveBrowser::Kind, 4> kinds = {
        ArchiveBrowser::Maps, ArchiveBrowser::Avatars, ArchiveBrowser::Models, ArchiveBrowser::Items
    };

    for (int i = 0; i < 4; ++i) {
        m_browsers[i] = std::make_unique<ArchiveBrowser>(kinds[i]);
        m_browsers[i]->onImportRequested = [this](const ImportRequest &r, const std::string &th) {
            if (onImportRequested) onImportRequested(r, th);
        };
        m_browsers[i]->onClientForYearRequested = [this](const std::string &pub, const std::string &name) {
            if (onClientForYearRequested) onClientForYearRequested(pub, name);
        };
        gtk_stack_add_named(GTK_STACK(m_stack), m_browsers[i]->widget(), StackNames[i]);

        m_tabBtns[i] = gtk_toggle_button_new();
        GtkWidget *lblBox = Theme::makeTabLabel("", KindIcons[i], false, &m_tabLabels[i], &m_tabImgs[i]);
        gtk_container_add(GTK_CONTAINER(m_tabBtns[i]), lblBox);
        gtk_box_pack_start(GTK_BOX(bar), m_tabBtns[i], FALSE, FALSE, 0);

        struct Target { ArchivePage *self; int idx; };
        auto *t = new Target{this, i};
        auto onToggled = +[](GtkToggleButton *b, gpointer data) {
            auto *tgt = static_cast<Target *>(data);
            if (tgt->self->m_switching) return;
            if (gtk_toggle_button_get_active(b)) {
                tgt->self->selectKind(tgt->idx);
            } else if (tgt->self->m_current == tgt->idx) {
                gtk_toggle_button_set_active(b, TRUE);
            }
        };
        g_signal_connect_data(
            m_tabBtns[i], "toggled", G_CALLBACK(onToggled), t,
            [](gpointer d, GClosure *) { delete static_cast<Target *>(d); },
            static_cast<GConnectFlags>(0));
    }

    m_themeListenerId = Theme::addChangedListener([this]() { refreshIcons(); });
    m_langListenerId = Languages::addChangedListener([this]() { retranslate(); });

    retranslate();
    selectKind(0);
}

ArchivePage::~ArchivePage() {
    if (m_themeListenerId) Theme::removeChangedListener(m_themeListenerId);
    if (m_langListenerId) Languages::removeChangedListener(m_langListenerId);
}

void ArchivePage::selectKind(int idx) {
    if (idx < 0 || idx >= 4) return;
    m_current = idx;
    m_switching = true;
    for (int i = 0; i < 4; ++i) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_tabBtns[i]), i == idx ? TRUE : FALSE);
    }
    m_switching = false;
    gtk_stack_set_visible_child_name(GTK_STACK(m_stack), StackNames[idx]);
    if (m_root && gtk_widget_get_mapped(m_root)) {
        load();
    }
}

void ArchivePage::load() {
    if (m_current >= 0 && m_current < 4 && m_browsers[m_current]) {
        m_browsers[m_current]->ensureLoaded();
    }
}

void ArchivePage::refreshIcons() {
    for (int i = 0; i < 4; ++i) {
        Theme::updateTabLabelIcon(m_tabImgs[i], KindIcons[i], false);
    }
}

void ArchivePage::retranslate() {
    const std::array<std::string, 4> labels = {
        I18n::tr("ArchivePage", "Maps"),
        I18n::tr("ArchivePage", "Avatars"),
        I18n::tr("ArchivePage", "Models"),
        I18n::tr("ArchivePage", "Items"),
    };
    const std::array<std::string, 4> tips = {
        I18n::tr("ArchivePage", "Browse and download archived KoGaMa maps"),
        I18n::tr("ArchivePage", "Browse and download archived KoGaMa avatars"),
        I18n::tr("ArchivePage", "Browse and download archived KoGaMa models"),
        I18n::tr("ArchivePage", "Browse and download archived KoGaMa items"),
    };
    for (int i = 0; i < 4; ++i) {
        gtk_label_set_text(GTK_LABEL(m_tabLabels[i]), labels[i].c_str());
        gtk_widget_set_tooltip_text(m_tabBtns[i], tips[i].c_str());
    }
}
