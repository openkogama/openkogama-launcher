#include "creditsdialog.h"
#include "core/gtkutil.h"
#include "core/i18n.h"
#include "core/imageutil.h"

#include <utility>
#include <vector>

void CreditsDialog::show(GtkWindow *parent) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("CreditsDialog", "Credits").c_str(), parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("CreditsDialog", "Close").c_str(), GTK_RESPONSE_CLOSE,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 380, -1);
    gtk_window_set_resizable(GTK_WINDOW(dlg), FALSE);
    GtkUtil::setWindowIcon(GTK_WINDOW(dlg), "/logo.png");

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 20);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    if (auto pb = ImageUtil::fromResource("/logo.png", 72, 72)) {
        GtkWidget *img = gtk_image_new_from_pixbuf(pb.get());
        gtk_widget_set_halign(img, GTK_ALIGN_CENTER);
        gtk_box_pack_start(GTK_BOX(box), img, FALSE, FALSE, 4);
    }

    GtkWidget *title = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(title), "<span size=\"xx-large\" weight=\"bold\">OPENKOGAMA</span>");
    gtk_widget_set_halign(title, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(box), title, FALSE, FALSE, 2);

    GtkWidget *author = GtkUtil::makeLabel(I18n::tr("CreditsDialog", "Made by nightus"), true, 0.5f);
    GtkUtil::addClass(author, "muted");
    gtk_box_pack_start(GTK_BOX(box), author, FALSE, FALSE, 6);

    gtk_box_pack_start(GTK_BOX(box), GtkUtil::makeSeparator(), FALSE, FALSE, 8);

    GtkWidget *thanks = GtkUtil::makeLabel(I18n::tr("CreditsDialog", "Thanks to"));
    GtkUtil::addClass(thanks, "heading-label");
    gtk_box_pack_start(GTK_BOX(box), thanks, FALSE, FALSE, 4);

    GtkWidget *scrolled = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scrolled), 280);
    GtkWidget *listBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_add(GTK_CONTAINER(scrolled), listBox);
    gtk_box_pack_start(GTK_BOX(box), scrolled, TRUE, TRUE, 0);

    const std::vector<std::pair<const char *, const char *>> entries = {
        {"Becko", "Huge thanks, the main inspiration for this project, and the packet captures"},
        {"LazyLemon", "Info on how things looked in old versions, help with the launcher, founding r/OpenKogama, and Russian translation"},
        {"bustersky", "Archiving the standalone builds"},
        {"kamilslimak", "Finding the 2012 build"},
        {"Dylinn", "Announcing OpenKogama on Regama"},
        {"Zpayer", "Announcing OpenKogama"},
        {"loafio", "Sharing OpenKogama on his server"},
        {"Limeen", "Translating the website and the launcher into French"},
        {"lordscorpioni", "Translating the website and the launcher into Spanish"},
        {"podleshik", "Translating the launcher into Russian"},
        {"reddevil", "Porting the launcher to Linux, the archive browser with 3D avatar previews, translating the launcher into Turkish, resizable windows in older versions, and fixing joins through P2P."},
    };

    for (const auto &[name, reason] : entries) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
        GtkWidget *n = GtkUtil::makeLabel(name);
        GtkUtil::addClass(n, "bold-label");
        GtkWidget *r = GtkUtil::makeLabel(reason, true);
        GtkUtil::addClass(r, "muted");
        gtk_box_pack_start(GTK_BOX(row), n, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), r, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(listBox), row, FALSE, FALSE, 0);
    }

    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}
