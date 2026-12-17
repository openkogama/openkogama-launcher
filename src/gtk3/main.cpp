#include "languages.h"
#include "links.h"
#include "mainwindow.h"
#include "theme.h"
#include "updater.h"
#include "webplayerruntime.h"
#include "core/http.h"
#include "core/util.h"

#include <gtk/gtk.h>

int main(int argc, char *argv[]) {
    Updater::startup();
    Http::init();

    const std::string link = Links::find(argc, argv);
    if (!link.empty() && Links::forward(link)) {
        return 0;
    }

    gtk_init(&argc, &argv);
    g_set_prgname("openkogama-launcher");
    g_set_application_name("OpenKogama Launcher");

    Theme::apply();
    Languages::install();
    Links::registerScheme();

    MainWindow w;
    if (Links::importOf(link)) {
        w.skipStartupLaunch();
    }
    Links::listen([&w](const std::string &opened) {
        w.openLink(opened);
    });

    w.show();
    w.checkForUpdates();

    if (!link.empty()) {
        Util::postToMain([&w, link]() { w.openLink(link); });
    }

    gtk_main();
    WebPlayerRuntime::stopPolicyServer();
    Links::stopListening();
    return 0;
}
