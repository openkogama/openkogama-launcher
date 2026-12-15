#include "versionprompt.h"
#include "languages.h"
#include "core/gtkutil.h"
#include "core/i18n.h"

VersionPrompt::VersionPrompt(Kind kind) : m_kind(kind) {
    m_root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_valign(m_root, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(m_root, GTK_ALIGN_CENTER);
    GtkUtil::addClass(m_root, "transparent-bg");

    m_title = GtkUtil::makeLabel("", true, 0.5f);
    GtkUtil::addClass(m_title, "title-label");
    m_text = GtkUtil::makeLabel("", true, 0.5f);
    GtkUtil::addClass(m_text, "muted");
    m_openBtn = GtkUtil::makeButton("", true, 200);
    m_addBtn = GtkUtil::makeButton("", true, 200);
    gtk_widget_set_halign(m_openBtn, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(m_addBtn, GTK_ALIGN_CENTER);

    gtk_box_pack_start(GTK_BOX(m_root), m_title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_root), m_text, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(m_root), m_openBtn, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(m_root), m_addBtn, FALSE, FALSE, 4);

    g_signal_connect(m_openBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<VersionPrompt *>(d);
        if (self->onOpenRequested) self->onOpenRequested();
    }), this);

    g_signal_connect(m_addBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<VersionPrompt *>(d);
        if (self->onAddRequested) self->onAddRequested();
    }), this);

    m_langListenerId = Languages::addChangedListener([this]() { retranslate(); });
    retranslate();
    setInstalled(false);
}

VersionPrompt::~VersionPrompt() {
    if (m_langListenerId) Languages::removeChangedListener(m_langListenerId);
}

void VersionPrompt::setInstalled(bool installed) {
    m_installed = installed;
    gtk_widget_set_visible(m_openBtn, installed ? TRUE : FALSE);
    gtk_widget_set_visible(m_addBtn, installed ? FALSE : TRUE);
    retranslate();
}

void VersionPrompt::retranslate() {
    if (m_kind == Avatars) {
        gtk_label_set_text(GTK_LABEL(m_title), I18n::tr("VersionPrompt", "Your avatars").c_str());
        gtk_label_set_text(GTK_LABEL(m_text),
                           m_installed
                               ? I18n::tr("VersionPrompt", "They are saved in your game version. Open it to see them.").c_str()
                               : I18n::tr("VersionPrompt", "Add a game version first, then your avatars show up here.").c_str());
    } else {
        gtk_label_set_text(GTK_LABEL(m_title), I18n::tr("VersionPrompt", "Your inventory").c_str());
        gtk_label_set_text(GTK_LABEL(m_text),
                           m_installed
                               ? I18n::tr("VersionPrompt", "Your models and items are saved in your game version. Open it to see them.").c_str()
                               : I18n::tr("VersionPrompt", "Add a game version first, then your models and items show up here.").c_str());
    }
    gtk_button_set_label(GTK_BUTTON(m_openBtn), I18n::tr("VersionPrompt", "Open game version").c_str());
    gtk_button_set_label(GTK_BUTTON(m_addBtn), I18n::tr("VersionPrompt", "Add my first version...").c_str());
}
