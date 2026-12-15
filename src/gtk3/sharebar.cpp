#include "sharebar.h"
#include "paths.h"
#include "serverconfigdialog.h"
#include "settings.h"
#include "theme.h"
#include "tilegrid.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/imageutil.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>

namespace {

void setIconButton(GtkWidget *btn, std::string_view iconPath, const std::string &tooltip) {
    if (!btn) return;
    if (auto pb = Theme::icon(iconPath, 14, 14)) {
        gtk_button_set_image(GTK_BUTTON(btn), gtk_image_new_from_pixbuf(pb.get()));
        gtk_button_set_label(GTK_BUTTON(btn), "");
        gtk_button_set_always_show_image(GTK_BUTTON(btn), TRUE);
    } else {
        gtk_button_set_label(GTK_BUTTON(btn), tooltip.c_str());
    }
    gtk_widget_set_tooltip_text(btn, tooltip.c_str());
}

} // namespace

ShareBar::ShareBar() {
    m_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkUtil::addClass(m_box, "share-bar");
    gtk_widget_set_tooltip_text(m_box, I18n::tr("ShareBar", "Players type the code in Servers, Join with code").c_str());
    gtk_widget_set_no_show_all(m_box, TRUE);

    m_textLbl = GtkUtil::makeLabel("");
    gtk_label_set_selectable(GTK_LABEL(m_textLbl), TRUE);
    m_codeLbl = GtkUtil::makeLabel("");
    gtk_label_set_selectable(GTK_LABEL(m_codeLbl), TRUE);
    GtkUtil::addClass(m_codeLbl, "bold-label");
    gtk_widget_set_margin_start(m_codeLbl, 12);

    m_infoLbl = GtkUtil::makeLabel("");
    gtk_label_set_selectable(GTK_LABEL(m_infoLbl), TRUE);
    GtkUtil::addClass(m_infoLbl, "muted");
    gtk_widget_set_margin_start(m_infoLbl, 12);

    m_copyBtn = GtkUtil::makeFlatIconButton("", "");
    setIconButton(m_copyBtn, "/copy.svg", I18n::tr("ShareBar", "Copy code"));
    m_newCodeBtn = GtkUtil::makeFlatIconButton("", "");
    setIconButton(m_newCodeBtn, "/new-code.svg",
                  I18n::tr("ShareBar", "New code") + "\n" +
                      I18n::tr("ShareBar", "Players with the old code can no longer join"));
    m_settingsBtn = GtkUtil::makeFlatIconButton("", "");
    setIconButton(m_settingsBtn, "/settings.svg", I18n::tr("ShareBar", "Server settings"));
    m_stopBtn = GtkUtil::makeFlatIconButton("", "");
    setIconButton(m_stopBtn, "/stop.svg", I18n::tr("ShareBar", "Stop hosting"));

    gtk_box_pack_start(GTK_BOX(m_box), m_textLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_box), m_codeLbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_box), m_infoLbl, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(m_box), m_stopBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(m_box), m_settingsBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(m_box), m_newCodeBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(m_box), m_copyBtn, FALSE, FALSE, 0);

    g_signal_connect(m_copyBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        auto *self = static_cast<ShareBar *>(data);
        GtkUtil::copyText(Tunnel::display(self->m_codeText));
        setIconButton(self->m_copyBtn, "/copied.svg", I18n::tr("ShareBar", "Copied"));
        Util::cancelTimer(self->m_copyResetTimer);
        std::weak_ptr<bool> weak = self->m_alive;
        self->m_copyResetTimer = Util::postAfterMs(1500, [self, weak]() {
            if (weak.expired()) return;
            self->m_copyResetTimer = 0;
            if (self->m_copyBtn) {
                setIconButton(self->m_copyBtn, "/copy.svg", I18n::tr("ShareBar", "Copy code"));
            }
        });
    }), this);

    g_signal_connect(m_newCodeBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        auto *self = static_cast<ShareBar *>(data);
        if (self->m_listed) self->leavePublicList(self->m_secret);
        self->m_secret = Settings::newPublicSecret();
        self->restart();
    }), this);

    g_signal_connect(m_settingsBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        auto *self = static_cast<ShareBar *>(data);
        if (self->onSettingsRequested) self->onSettingsRequested();
    }), this);

    g_signal_connect(m_stopBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        static_cast<ShareBar *>(data)->stop();
    }), this);
}

ShareBar::~ShareBar() {
    m_alive.reset();
    Util::cancelTimer(m_slowTimer);
    Util::cancelTimer(m_copyResetTimer);
    Util::cancelTimer(m_thumbRetryTimer);
    Util::cancelTimer(m_thumbRefreshTimer);
    if (m_tunnel) m_tunnel->stop();
}

bool ShareBar::isVisible() const {
    return m_box && gtk_widget_get_visible(m_box);
}

std::string ShareBar::statusText() const {
    std::string out;
    if (m_codeLbl && gtk_widget_get_visible(m_codeLbl)) out += gtk_label_get_text(GTK_LABEL(m_codeLbl));
    if (m_infoLbl && gtk_widget_get_visible(m_infoLbl)) {
        if (!out.empty()) out += " | ";
        out += gtk_label_get_text(GTK_LABEL(m_infoLbl));
    }
    return out;
}

void ShareBar::clickStop() {
    stop();
}

void ShareBar::share(int world, const std::string &name, const std::string &version) {
    m_world = world;
    m_name = name;
    m_version = version;
    Settings::setHostWorld(world);
    startTunnel();
}

void ShareBar::setVersion(const std::string &version) {
    m_version = version;
    if (m_world > 0 && m_tunnel && m_tunnel->isRunning()) {
        restart();
    }
}

void ShareBar::restart() {
    if (m_world <= 0) return;
    startTunnel();
}

void ShareBar::stop() {
    Util::cancelTimer(m_slowTimer);
    Util::cancelTimer(m_thumbRetryTimer);
    Util::cancelTimer(m_thumbRefreshTimer);
    if (m_listed && !m_secret.empty()) leavePublicList(m_secret);
    if (m_tunnel) {
        m_tunnel->onSaid = nullptr;
        m_tunnel->onEnded = nullptr;
        m_tunnel->stop();
        m_tunnel.reset();
    }
    m_world = 0;
    m_players = 0;
    m_codeText.clear();
    gtk_widget_hide(m_box);
    if (onHostedWorldChanged) onHostedWorldChanged(0);
}

void ShareBar::startTunnel() {
    Util::cancelTimer(m_slowTimer);
    Util::cancelTimer(m_thumbRetryTimer);
    Util::cancelTimer(m_thumbRefreshTimer);
    if (m_tunnel) {
        m_tunnel->onSaid = nullptr;
        m_tunnel->onEnded = nullptr;
        m_tunnel->stop();
        m_tunnel.reset();
    }

    auto cfg = ServerConfigDialog::current();
    std::string title = JsonUtil::get(cfg, "title", "");
    if (Util::trim(title).empty()) {
        std::string nick = Settings::nickname();
        title = nick.empty() ? m_name : (m_name + " (" + nick + ")");
    }
    m_listed = JsonUtil::get(cfg, "public", false);
    m_secret = m_listed ? Settings::publicSecret() : Tunnel::newSecret();
    m_players = 0;
    m_codeText.clear();

    nlohmann::json info = {
        {"title", title},
        {"version", m_version},
        {"world", m_world},
    };
    if (cfg.contains("clients") && cfg["clients"].is_array() && !cfg["clients"].empty()) {
        info["clients"] = cfg["clients"];
    } else if (!JsonUtil::get(cfg, "mixedClients", false) && !m_version.empty()) {
        info["clients"] = nlohmann::json::array({m_version});
    }

    updateUi(false, false);
    gtk_widget_show(m_box);
    gtk_widget_show(m_textLbl);
    gtk_widget_show(m_infoLbl);
    gtk_widget_show(m_settingsBtn);
    gtk_widget_show(m_stopBtn);
    if (onHostedWorldChanged) onHostedWorldChanged(m_world);

    std::weak_ptr<bool> weak = m_alive;
    m_slowTimer = Util::postAfterMs(10000, [this, weak]() {
        if (weak.expired()) return;
        m_slowTimer = 0;
        if (m_codeText.empty()) {
            gtk_label_set_text(GTK_LABEL(m_infoLbl),
                               I18n::tr("ShareBar", "Still reaching the P2P servers...").c_str());
        }
    });

    m_tunnel = Tunnel::host(m_secret, info.dump(), m_listed);
    m_tunnel->onSaid = [this, weak, title](const std::string &word, const std::string &rest) {
        if (weak.expired()) return;
        if (word == "code") {
            Util::cancelTimer(m_slowTimer);
            m_codeText = Tunnel::normalize(rest);
            updateUi(true, false);
            if (m_listed && !m_codeText.empty()) {
                if (onListed) onListed(Tunnel::address(m_codeText), title);
                uploadThumbnail(3);
                m_thumbRefreshTimer = Util::addRepeatingTimerMs(300000, [this, weak]() {
                    if (weak.expired() || m_codeText.empty()) return false;
                    uploadThumbnail(1);
                    return true;
                });
            }
        } else if (word == "players") {
            m_players = std::max(0, std::atoi(rest.c_str()));
            if (!m_codeText.empty()) updateUi(true, false);
        } else if (word == "error") {
            Util::cancelTimer(m_slowTimer);
            updateUi(false, true, rest);
        }
    };
    m_tunnel->onEnded = [this, weak]() {
        if (weak.expired()) return;
        Util::cancelTimer(m_slowTimer);
        if (m_world != 0 && !m_codeText.empty()) {
            m_players = 0;
            updateUi(false, true, I18n::tr("ShareBar", "Hosting ended"));
        }
        if (onHostedWorldChanged) onHostedWorldChanged(0);
    };
}

void ShareBar::updateUi(bool live, bool failed, const std::string &error) {
    if (failed) {
        gtk_label_set_text(GTK_LABEL(m_textLbl),
                           I18n::fmt(I18n::tr("ShareBar", "Could not host %1: %2"), m_name, error).c_str());
        gtk_widget_hide(m_codeLbl);
        gtk_widget_hide(m_infoLbl);
        gtk_widget_hide(m_copyBtn);
        gtk_widget_hide(m_newCodeBtn);
        gtk_widget_hide(m_settingsBtn);
        setIconButton(m_stopBtn, "/close.svg", I18n::tr("ShareBar", "Close"));
        gtk_widget_show(m_stopBtn);
        return;
    }

    gtk_label_set_text(GTK_LABEL(m_textLbl),
                       I18n::fmt(I18n::tr("ShareBar", "Hosting %1"), m_name).c_str());
    gtk_widget_show(m_settingsBtn);
    setIconButton(m_stopBtn, "/stop.svg", I18n::tr("ShareBar", "Stop hosting"));
    gtk_widget_show(m_stopBtn);

    if (live) {
        gtk_label_set_text(GTK_LABEL(m_codeLbl),
                           I18n::fmt(I18n::tr("ShareBar", "Code %1"), Tunnel::display(m_codeText)).c_str());
        gtk_widget_set_tooltip_text(
            m_codeLbl,
            m_listed ? I18n::tr("ShareBar", "A public server keeps its code").c_str()
                     : I18n::tr("ShareBar", "Every time you host, the code is new").c_str());
        gtk_widget_show(m_codeLbl);
        gtk_widget_show(m_copyBtn);
        gtk_widget_show(m_newCodeBtn);
        std::string info = (m_players == 0)
                               ? I18n::tr("ShareBar", "Nobody joined yet")
                               : I18n::trn("ShareBar", "%n player(s) joined", m_players);
        gtk_label_set_text(GTK_LABEL(m_infoLbl), info.c_str());
        gtk_widget_show(m_infoLbl);
    } else {
        gtk_widget_hide(m_codeLbl);
        gtk_widget_hide(m_copyBtn);
        gtk_widget_hide(m_newCodeBtn);
        gtk_label_set_text(GTK_LABEL(m_infoLbl), I18n::tr("ShareBar", "Getting a code...").c_str());
        gtk_widget_show(m_infoLbl);
    }
}

void ShareBar::uploadThumbnail(int retriesLeft) {
    if (!m_listed || m_world <= 0 || m_secret.empty()) return;
    HttpRequest req;
    req.url = LocalServerUrl + "/api/server/thumbnail?world=" + std::to_string(m_world);
    req.timeoutMs = 5000;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, retriesLeft](HttpResponse res) {
        if (weak.expired() || !m_listed) return;
        if (res.status == 404 && retriesLeft > 0) {
            m_thumbRetryTimer = Util::postAfterMs(5000, [this, weak, retriesLeft]() {
                if (weak.expired()) return;
                m_thumbRetryTimer = 0;
                uploadThumbnail(retriesLeft - 1);
            });
            return;
        }
        if (!res.ok() || res.body.empty()) return;
        auto pb = ImageUtil::decodeValidated(res.body);
        if (!pb) return;
        auto cropped = ImageUtil::coverScale(pb.get(), TileGrid::ShareImageW, TileGrid::ShareImageH);
        if (!cropped) return;

        std::string jpg;
        for (int q : {80, 60, 40}) {
            jpg = ImageUtil::encodeJpeg(cropped.get(), q);
            if (!jpg.empty() && jpg.size() <= 64 * 1024) break;
        }
        if (jpg.empty() || jpg.size() > 64 * 1024) return;

        HttpRequest up;
        up.method = "POST";
        up.url = Settings::publicList() + "/thumbnail";
        up.contentType = "image/jpeg";
        up.headers["X-Server-Secret"] = m_secret;
        up.body = std::move(jpg);
        up.timeoutMs = 10000;
        Http::async(std::move(up), nullptr);
    });
}

void ShareBar::leavePublicList(const std::string &secret) {
    HttpRequest req;
    req.method = "POST";
    req.url = Settings::publicList() + "/announce";
    req.contentType = "application/json";
    req.body = nlohmann::json({{"secret", secret}, {"left", true}}).dump();
    req.timeoutMs = 5000;
    Http::async(std::move(req), nullptr);
}
