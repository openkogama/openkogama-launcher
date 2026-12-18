#include "serverspage.h"
#include "languages.h"
#include "theme.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/http.h"
#include "core/i18n.h"
#include "core/imageutil.h"
#include "core/util.h"

#include <algorithm>
#include <cctype>

namespace {

constexpr int64_t DownloadLimit = 2 * 1024 * 1024;
constexpr int64_t ListLimit = 256 * 1024;
constexpr size_t PublicLimit = 200;
constexpr size_t ClientsLimit = 10;
constexpr unsigned int PlayingEveryMs = 60000;
constexpr unsigned int RefreshMs = 10000;

std::string shortAddress(const std::string &address) {
    if (Tunnel::isAddress(address)) {
        return Tunnel::display(Tunnel::code(address));
    }
    Util::Url u = Util::Url::parse(address);
    if (!u.valid) return address;
    bool omitPort = (u.port <= 0) ||
                    (u.scheme == "http" && u.port == 8080) ||
                    (u.scheme == "https" && u.port == 443);
    if (omitPort) return u.host;
    return u.host + ":" + std::to_string(u.port);
}

std::string sharedAddress(const std::string &address) {
    if (Tunnel::isAddress(address)) return Tunnel::display(Tunnel::code(address));
    Util::Url u = Util::Url::parse(address);
    if (u.valid && u.scheme == "https") return address;
    return shortAddress(address);
}

std::vector<std::string> addressCandidates(const std::string &entered) {
    Util::Url u = Util::Url::parse("http://" + entered);
    if (!u.valid || u.host.empty()) return {};
    bool plainHttp = u.isIpAddress() || Util::equalsI(u.host, "localhost");
    std::string hostPart = (u.host.find(':') != std::string::npos) ? ("[" + u.host + "]") : u.host;
    if (u.port > 0) {
        std::string hp = hostPart + ":" + std::to_string(u.port);
        if (plainHttp) return {"http://" + hp, "https://" + hp};
        return {"https://" + hp, "http://" + hp};
    }
    if (plainHttp) return {"http://" + hostPart + ":8080", "https://" + hostPart};
    return {"https://" + hostPart, "http://" + hostPart + ":8080", "http://" + hostPart};
}

} // namespace

ServersPage::ServersPage() : m_publicTab(Settings::publicView()) {
    m_root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(m_root, 8);

    // Sub-tabs: Public / Saved
    GtkWidget *tabBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkUtil::addClass(tabBar, "subtab-bar");
    m_publicTabBtn = gtk_toggle_button_new();
    GtkWidget *pubBox = Theme::makeTabLabel(I18n::tr("ServersPage", "Public"), "globe", false,
                                            &m_publicTabLabel, &m_publicTabIcon);
    gtk_container_add(GTK_CONTAINER(m_publicTabBtn), pubBox);
    gtk_widget_set_tooltip_text(m_publicTabBtn, I18n::tr("ServersPage", "Servers that anyone can join").c_str());

    m_savedTabBtn = gtk_toggle_button_new();
    GtkWidget *savBox = Theme::makeTabLabel(I18n::tr("ServersPage", "Saved"), "star", false,
                                            &m_savedTabLabel, &m_savedTabIcon);
    gtk_container_add(GTK_CONTAINER(m_savedTabBtn), savBox);
    gtk_widget_set_tooltip_text(m_savedTabBtn, I18n::tr("ServersPage", "Servers you added or joined with a code").c_str());

    gtk_box_pack_start(GTK_BOX(tabBar), m_publicTabBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tabBar), m_savedTabBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_root), tabBar, FALSE, FALSE, 0);

    // Toolbar
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_searchEntry = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_searchEntry),
                                   I18n::tr("ServersPage", "Search servers...").c_str());
    m_joinCodeBtn = GtkUtil::makeButton(I18n::tr("ServersPage", "Join with code"));
    gtk_widget_set_tooltip_text(m_joinCodeBtn, I18n::tr("ServersPage", "Join a hosted world with its code").c_str());
    m_addBtn = GtkUtil::makeButton(I18n::tr("ServersPage", "Add server..."));
    gtk_box_pack_start(GTK_BOX(toolbar), m_searchEntry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), m_joinCodeBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), m_addBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_root), toolbar, FALSE, FALSE, 0);

    // Empty label
    m_emptyLabel = GtkUtil::makeLabel("", true, 0.0f);
    GtkUtil::addClass(m_emptyLabel, "muted");
    gtk_widget_set_no_show_all(m_emptyLabel, TRUE);
    gtk_box_pack_start(GTK_BOX(m_root), m_emptyLabel, FALSE, FALSE, 0);

    // TileGrid
    m_grid = std::make_unique<TileGrid>(TileGrid::WideTileW, TileGrid::WideTileH, false);
    gtk_box_pack_start(GTK_BOX(m_root), m_grid->widget(), TRUE, TRUE, 0);

    // Divider & Bottom actions
    gtk_box_pack_start(GTK_BOX(m_root), GtkUtil::makeSeparator(), FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_selectedLabel = GtkUtil::makeLabel(I18n::tr("ServersPage", "No server selected"));
    m_addressLabel = GtkUtil::makeLabel("");
    GtkUtil::addClass(m_addressLabel, "muted");
    gtk_label_set_selectable(GTK_LABEL(m_addressLabel), TRUE);

    m_moreBtn = GtkUtil::makeFlatIconButton("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", I18n::tr("ServersPage", "More"));
    m_joinBtn = GtkUtil::makeButton(I18n::tr("ServersPage", "&Join"), true, 96);

    gtk_box_pack_start(GTK_BOX(actions), m_selectedLabel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), m_addressLabel, FALSE, FALSE, 6);
    gtk_box_pack_end(GTK_BOX(actions), m_joinBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(actions), m_moreBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m_root), actions, FALSE, FALSE, 0);

    // Wire signals
    g_signal_connect(m_publicTabBtn, "toggled", G_CALLBACK(+[](GtkToggleButton *b, gpointer d) {
        auto *self = static_cast<ServersPage *>(d);
        if (self->m_switchingTab) return;
        if (gtk_toggle_button_get_active(b)) self->setPublicTab(true);
        else if (self->m_publicTab) gtk_toggle_button_set_active(b, TRUE);
    }), this);

    g_signal_connect(m_savedTabBtn, "toggled", G_CALLBACK(+[](GtkToggleButton *b, gpointer d) {
        auto *self = static_cast<ServersPage *>(d);
        if (self->m_switchingTab) return;
        if (gtk_toggle_button_get_active(b)) self->setPublicTab(false);
        else if (!self->m_publicTab) gtk_toggle_button_set_active(b, TRUE);
    }), this);

    g_signal_connect(m_searchEntry, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer d) {
        static_cast<ServersPage *>(d)->filter();
    }), this);

    g_signal_connect(m_joinCodeBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<ServersPage *>(d)->joinWithCodeDialog();
    }), this);

    g_signal_connect(m_addBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<ServersPage *>(d)->addServerDialog();
    }), this);

    g_signal_connect(m_joinBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        static_cast<ServersPage *>(d)->clickJoin();
    }), this);

    g_signal_connect(m_moreBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer d) {
        auto *self = static_cast<ServersPage *>(d);
        int idx = self->m_grid->currentIndex();
        self->showContextMenu(idx, nullptr);
    }), this);

    m_grid->onSelectionChanged = [this]() { updateSelection(); };
    m_grid->onItemActivated = [this](size_t) { clickJoin(); };
    m_grid->onContextMenu = [this](int idx, GdkEventButton *ev) { showContextMenu(idx, ev); };
    m_grid->onDeletePressed = [this]() { removeSelectedServer(); };
    m_grid->onRefreshPressed = [this]() { refresh(); };

    m_themeListenerId = Theme::addChangedListener([this]() {
        updateTabChrome();
        load(selectedAddress());
    });
    m_langListenerId = Languages::addChangedListener([this]() {
        retranslate();
    });

    m_refreshTimer = Util::addRepeatingTimerMs(RefreshMs, [this]() {
        if (m_root && gtk_widget_get_mapped(m_root)) refresh();
        return true;
    });

    updateTabChrome();
    setPublicTab(m_publicTab);
    setCanJoin(false);
}

ServersPage::~ServersPage() {
    m_alive.reset();
    Util::cancelTimer(m_refreshTimer);
    if (m_themeListenerId) Theme::removeChangedListener(m_themeListenerId);
    if (m_langListenerId) Languages::removeChangedListener(m_langListenerId);
    if (m_searchEntry && GTK_IS_WIDGET(m_searchEntry)) {
        g_signal_handlers_disconnect_by_data(m_searchEntry, this);
    }
    for (auto &t : m_activeTunnels) {
        if (t) t->stop();
    }
}

void ServersPage::updateTabChrome() {
    Theme::updateTabLabelIcon(m_publicTabIcon, "globe", false);
    Theme::updateTabLabelIcon(m_savedTabIcon, "star", false);
}

void ServersPage::retranslate() {
    if (m_publicTabLabel) {
        gtk_label_set_text(GTK_LABEL(m_publicTabLabel), I18n::tr("ServersPage", "Public").c_str());
    }
    if (m_savedTabLabel) {
        gtk_label_set_text(GTK_LABEL(m_savedTabLabel), I18n::tr("ServersPage", "Saved").c_str());
    }
    if (m_publicTabBtn) gtk_widget_set_tooltip_text(m_publicTabBtn, I18n::tr("ServersPage", "Servers that anyone can join").c_str());
    if (m_savedTabBtn) gtk_widget_set_tooltip_text(m_savedTabBtn, I18n::tr("ServersPage", "Servers you added or joined with a code").c_str());
    if (m_searchEntry) gtk_entry_set_placeholder_text(GTK_ENTRY(m_searchEntry), I18n::tr("ServersPage", "Search servers...").c_str());
    if (m_joinCodeBtn) {
        gtk_button_set_label(GTK_BUTTON(m_joinCodeBtn), I18n::tr("ServersPage", "Join with code").c_str());
        gtk_widget_set_tooltip_text(m_joinCodeBtn, I18n::tr("ServersPage", "Join a hosted world with its code").c_str());
    }
    if (m_addBtn) gtk_button_set_label(GTK_BUTTON(m_addBtn), I18n::tr("ServersPage", "Add server...").c_str());
    if (m_moreBtn) gtk_widget_set_tooltip_text(m_moreBtn, I18n::tr("ServersPage", "More").c_str());
    if (m_joinBtn) {
        std::string txt = I18n::tr("ServersPage", "&Join");
        std::replace(txt.begin(), txt.end(), '&', '_');
        gtk_button_set_use_underline(GTK_BUTTON(m_joinBtn), TRUE);
        gtk_button_set_label(GTK_BUTTON(m_joinBtn), txt.c_str());
    }
    load(selectedAddress());
}

GtkWindow *ServersPage::parentWindow() const {
    GtkWidget *top = m_root ? gtk_widget_get_toplevel(m_root) : nullptr;
    return (top && GTK_IS_WINDOW(top)) ? GTK_WINDOW(top) : nullptr;
}

void ServersPage::setCanJoin(bool enabled) {
    m_canJoin = enabled;
    updateSelection();
}

void ServersPage::setPublicTab(bool pub) {
    m_publicTab = pub;
    Settings::setPublicView(pub);
    m_switchingTab = true;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_publicTabBtn), pub ? TRUE : FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m_savedTabBtn), pub ? FALSE : TRUE);
    m_switchingTab = false;
    load(Settings::currentServer());
    refresh();
}

std::string ServersPage::selectedAddress() const {
    int idx = m_grid->currentIndex();
    if (idx < 0 || static_cast<size_t>(idx) >= m_grid->count()) return {};
    return m_grid->item(static_cast<size_t>(idx)).key;
}

std::string ServersPage::selectedAddressLabel() const {
    return m_addressLabel ? gtk_label_get_text(GTK_LABEL(m_addressLabel)) : "";
}

bool ServersPage::joinEnabled() const {
    return m_joinBtn && gtk_widget_get_sensitive(m_joinBtn) != FALSE;
}

void ServersPage::clickJoin() {
    std::string addr = selectedAddress();
    if (!m_canJoin || addr.empty()) return;
    Settings::setCurrentServer(addr);
    if (onJoinRequested) onJoinRequested(addr);
}

bool ServersPage::isSaved(const std::string &address) const {
    for (const auto &s : Settings::servers()) {
        if (s.address == address) return true;
    }
    return false;
}

bool ServersPage::canSaveSelected() const {
    std::string addr = selectedAddress();
    return m_publicTab && !addr.empty() && !isSaved(addr);
}

void ServersPage::saveSelectedToMyServers() {
    std::string addr = selectedAddress();
    if (addr.empty() || isSaved(addr)) return;
    auto list = Settings::servers();
    GameServer gs;
    gs.address = addr;
    gs.title = titleOf(addr);
    if (auto it = m_thumbnails.find(addr); it != m_thumbnails.end()) gs.thumbnail = it->second;
    gs.clients = clientsOf(addr);
    list.push_back(std::move(gs));
    Settings::setServers(list);
    updateSelection();
}

bool ServersPage::isPublic(const std::string &address) const {
    for (const auto &p : m_publicServers) {
        if (p.address == address) return true;
    }
    return false;
}

std::string ServersPage::titleOf(const std::string &address) const {
    for (const auto &p : m_publicServers) {
        if (p.address == address && !p.title.empty()) return p.title;
    }
    for (const auto &s : Settings::servers()) {
        if (s.address == address) {
            if (!s.name.empty()) return s.name;
            if (!s.title.empty()) return s.title;
        }
    }
    return shortAddress(address);
}

std::vector<std::string> ServersPage::clientsOf(const std::string &address) const {
    if (auto it = m_clients.find(address); it != m_clients.end()) return it->second;
    for (const auto &p : m_publicServers) {
        if (p.address == address) return p.clients;
    }
    for (const auto &s : Settings::servers()) {
        if (s.address == address) return s.clients;
    }
    return {};
}

void ServersPage::reportPlaying(const std::shared_ptr<ChildProcess> &game, const std::string &address) {
    if (!game || address.empty()) return;
    auto sendHeartbeat = [address](bool left) {
        nlohmann::json body = {{"address", address}};
        if (left) body["left"] = true;
        HttpRequest req;
        req.method = "POST";
        req.url = Settings::publicList() + "/playing";
        req.contentType = "application/json";
        req.body = body.dump();
        req.timeoutMs = 8000;
        Http::async(std::move(req), nullptr);
    };

    sendHeartbeat(false);
    std::weak_ptr<ChildProcess> weakGame = game;
    Util::addRepeatingTimerMs(PlayingEveryMs, [weakGame, sendHeartbeat]() {
        auto g = weakGame.lock();
        if (!g || !g->isRunning()) return false;
        sendHeartbeat(false);
        return true;
    });

    auto prev = game->onFinished;
    game->onFinished = [prev, sendHeartbeat](int code, bool crashed) {
        if (prev) prev(code, crashed);
        sendHeartbeat(true);
    };
}

void ServersPage::load(const std::string &selectAddress) {
    m_grid->clear();
    bool dark = Theme::dark();
    auto makePlaceholder = [&]() {
        return ImageUtil::placeholder(TileGrid::WideImageW, TileGrid::WideImageH, dark);
    };

    if (m_publicTab) {
        for (const auto &p : m_publicServers) {
            TileItem it;
            it.key = p.address;
            it.title = p.title.empty() ? shortAddress(p.address) : p.title;
            std::string st = I18n::trn("ServersPage", "%n player(s)", p.players);
            it.subtitle = p.clients.empty() ? st : (st + " \xC2\xB7 " + Util::join(p.clients, ", "));
            it.tooltip = shortAddress(p.address) + "\n" + st;
            if (!p.clients.empty()) {
                it.tooltip += "\n" + I18n::fmt(I18n::tr("ServersPage", "Versions: %1"), Util::join(p.clients, ", "));
            }
            auto thIt = m_thumbnails.find(p.address);
            if (thIt != m_thumbnails.end() && !thIt->second.empty()) {
                it.pixbuf = ImageUtil::decodeAny(thIt->second);
            }
            if (!it.pixbuf) it.pixbuf = makePlaceholder();
            m_grid->addItem(std::move(it));
        }
    } else {
        for (const auto &s : Settings::servers()) {
            if (!s.thumbnail.empty() && m_thumbnails.find(s.address) == m_thumbnails.end()) {
                m_thumbnails[s.address] = s.thumbnail;
            }
            if (!s.clients.empty() && m_clients.find(s.address) == m_clients.end()) {
                m_clients[s.address] = s.clients;
            }

            TileItem it;
            it.key = s.address;
            it.title = !s.name.empty() ? s.name : (!s.title.empty() ? s.title : shortAddress(s.address));
            std::string st = m_statuses.count(s.address) ? m_statuses[s.address] : I18n::tr("ServersPage", "Checking...");
            const auto &cl = m_clients[s.address];
            it.subtitle = cl.empty() ? st : (st + " \xC2\xB7 " + Util::join(cl, ", "));
            it.tooltip = shortAddress(s.address) + "\n" + st;
            if (!cl.empty()) {
                it.tooltip += "\n" + I18n::fmt(I18n::tr("ServersPage", "Versions: %1"), Util::join(cl, ", "));
            }
            auto thIt = m_thumbnails.find(s.address);
            if (thIt != m_thumbnails.end() && !thIt->second.empty()) {
                it.pixbuf = ImageUtil::decodeAny(thIt->second);
            }
            if (!it.pixbuf) it.pixbuf = makePlaceholder();
            m_grid->addItem(std::move(it));
        }
    }

    m_grid->rebuildLayout();
    if (!selectAddress.empty()) {
        m_grid->selectByKey(selectAddress);
    } else if (m_grid->count() > 0) {
        m_grid->selectIndex(0);
    }
    filter();
    updateSelection();
}

void ServersPage::filter() {
    std::string q = Util::trim(gtk_entry_get_text(GTK_ENTRY(m_searchEntry)));
    int firstVis = -1;
    for (size_t i = 0; i < m_grid->count(); ++i) {
        const auto &it = m_grid->item(i);
        bool match = q.empty() || Util::containsI(it.title, q) || Util::containsI(it.key, q);
        m_grid->setItemVisible(i, match);
        if (match && firstVis < 0) firstVis = static_cast<int>(i);
    }
    m_grid->rebuildLayout();

    int cur = m_grid->currentIndex();
    if ((cur < 0 || !m_grid->item(static_cast<size_t>(cur)).visible) && firstVis >= 0) {
        m_grid->selectIndex(firstVis);
    }

    size_t vis = m_grid->visibleCount();
    if (m_grid->count() == 0) {
        std::string msg;
        if (m_publicTab) {
            if (!m_publicLoaded) msg = I18n::tr("ServersPage", "Looking for public servers...");
            else if (m_publicFailed) msg = I18n::tr("ServersPage", "Could not load the public servers. Check your internet connection.");
            else msg = I18n::tr("ServersPage", "No public servers right now.");
        } else {
            msg = I18n::tr("ServersPage", "Add a server by its address, or join a hosted world with its code.");
        }
        gtk_label_set_text(GTK_LABEL(m_emptyLabel), msg.c_str());
        gtk_widget_show(m_emptyLabel);
    } else if (vis == 0) {
        gtk_label_set_text(GTK_LABEL(m_emptyLabel), I18n::tr("ServersPage", "No servers match your search.").c_str());
        gtk_widget_show(m_emptyLabel);
    } else {
        gtk_widget_hide(m_emptyLabel);
    }
    updateSelection();
}

void ServersPage::updateSelection() {
    std::string addr = selectedAddress();
    if (addr.empty()) {
        gtk_label_set_text(GTK_LABEL(m_selectedLabel), I18n::tr("ServersPage", "No server selected").c_str());
        gtk_label_set_text(GTK_LABEL(m_addressLabel), "");
        gtk_widget_set_sensitive(m_moreBtn, FALSE);
        gtk_widget_set_sensitive(m_joinBtn, FALSE);
    } else {
        int idx = m_grid->currentIndex();
        gtk_label_set_text(GTK_LABEL(m_selectedLabel),
                           idx >= 0 ? m_grid->item(static_cast<size_t>(idx)).title.c_str() : "");
        gtk_label_set_text(GTK_LABEL(m_addressLabel), shortAddress(addr).c_str());
        gtk_widget_set_sensitive(m_moreBtn, TRUE);
        gtk_widget_set_sensitive(m_joinBtn, m_canJoin ? TRUE : FALSE);
    }
    gtk_widget_set_tooltip_text(
        m_joinBtn, m_canJoin ? nullptr : I18n::tr("ServersPage", "Add a game version first").c_str());
}

void ServersPage::refresh() {
    if (m_publicTab) {
        fetchPublicList();
        return;
    }
    for (const auto &s : Settings::servers()) {
        if (Tunnel::isAddress(s.address)) probeCode(s.address);
        else probeSaved(s.address);
    }
}

void ServersPage::fetchPublicList() {
    HttpRequest req;
    req.url = Settings::publicList() + "/servers";
    req.timeoutMs = 8000;
    req.maxResponseBytes = ListLimit;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak](HttpResponse res) {
        if (weak.expired()) return;
        m_publicLoaded = true;
        if (!res.ok()) {
            m_publicFailed = true;
            filter();
            return;
        }
        auto arr = nlohmann::json::parse(res.body, nullptr, false);
        if (!arr.is_array()) {
            m_publicFailed = true;
            filter();
            return;
        }
        m_publicFailed = false;

        std::vector<PublicServer> next;
        std::set<std::string> seen;
        for (const auto &item : arr) {
            if (!item.is_object() || next.size() >= PublicLimit) continue;
            std::string addr = GameServer::addressOf(JsonUtil::get(item, "address", ""));
            if (addr.empty() || !seen.insert(addr).second) continue;
            PublicServer ps;
            ps.address = addr;
            ps.title = Util::sanitizeTitle(JsonUtil::get(item, "title", ""), 40);
            ps.players = std::clamp(JsonUtil::get(item, "players", 0), 0, 999);
            ps.hasThumbnail = JsonUtil::get(item, "thumbnail", false);
            if (item.contains("clients") && item["clients"].is_array()) {
                for (const auto &c : item["clients"]) {
                    if (!c.is_string() || ps.clients.size() >= ClientsLimit) continue;
                    std::string cs = Util::utf8Truncate(Util::trim(c.get<std::string>()), 64);
                    if (!cs.empty()) ps.clients.push_back(cs);
                }
            }
            next.push_back(std::move(ps));
        }

        bool changed = (next.size() != m_publicServers.size());
        if (!changed) {
            for (size_t i = 0; i < next.size(); ++i) {
                if (next[i].address != m_publicServers[i].address ||
                    next[i].title != m_publicServers[i].title ||
                    next[i].players != m_publicServers[i].players ||
                    next[i].clients != m_publicServers[i].clients) {
                    changed = true;
                    break;
                }
            }
        }
        m_publicServers = std::move(next);
        if (m_publicTab) {
            if (changed || m_grid->count() != m_publicServers.size()) load(selectedAddress());
            else filter();
        }

        for (const auto &p : m_publicServers) {
            if (p.hasThumbnail && m_thumbnails.find(p.address) == m_thumbnails.end()) {
                m_thumbnails[p.address] = "";
                fetchThumbnail(p.address,
                               Settings::publicList() + "/thumbnail?address=" + Util::urlEncode(p.address),
                               false);
            }
        }
    });
}

void ServersPage::setStatus(const std::string &address, const std::string &status,
                            const std::vector<std::string> &clients, bool overrideClients) {
    m_statuses[address] = status;
    if (overrideClients) m_clients[address] = clients;
    int idx = m_grid->findByKey(address);
    if (idx < 0) return;
    const auto &cl = m_clients[address];
    std::string sub = cl.empty() ? status : (status + " \xC2\xB7 " + Util::join(cl, ", "));
    m_grid->setItemSubtitle(static_cast<size_t>(idx), sub);
    std::string tip = shortAddress(address) + "\n" + status;
    if (!cl.empty()) tip += "\n" + I18n::fmt(I18n::tr("ServersPage", "Versions: %1"), Util::join(cl, ", "));
    m_grid->setItemTooltip(static_cast<size_t>(idx), tip);
}

void ServersPage::probeSaved(const std::string &address) {
    if (!m_pending.insert(address).second) return;

    HttpRequest req;
    req.url = address + "/api/server";
    req.timeoutMs = 8000;
    req.maxResponseBytes = 4096;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, address](HttpResponse res) {
        if (weak.expired()) return;

        if (res.status == 404) {
            HttpRequest ping;
            ping.url = address + "/ping";
            ping.timeoutMs = 8000;
            ping.maxResponseBytes = 4096;
            ping.followRedirects = false;
            Http::async(std::move(ping), [this, weak, address](HttpResponse pr) {
                if (weak.expired()) return;
                m_pending.erase(address);
                setStatus(address, pr.status == 200 ? I18n::tr("ServersPage", "Online")
                                                    : I18n::tr("ServersPage", "Offline"));
            });
            return;
        }

        m_pending.erase(address);
        if (res.status != 200) {
            setStatus(address, I18n::tr("ServersPage", "Offline"));
            return;
        }

        auto obj = nlohmann::json::parse(res.body, nullptr, false);
        if (!obj.is_object()) {
            setStatus(address, I18n::tr("ServersPage", "Offline"));
            return;
        }

        std::string title = Util::sanitizeTitle(JsonUtil::get(obj, "title", ""), 40);
        std::vector<std::string> clients;
        if (obj.contains("clients") && obj["clients"].is_array()) {
            for (const auto &c : obj["clients"]) {
                if (!c.is_string() || clients.size() >= ClientsLimit) continue;
                std::string cs = Util::utf8Truncate(Util::trim(c.get<std::string>()), 64);
                if (!cs.empty()) clients.push_back(cs);
            }
        }

        auto list = Settings::servers();
        bool changed = false;
        std::string customName;
        for (auto &s : list) {
            if (s.address != address) continue;
            customName = s.name;
            if (!title.empty() && s.title != title) { s.title = title; changed = true; }
            if (s.clients != clients) { s.clients = clients; changed = true; }
            break;
        }
        if (changed) Settings::setServers(list);

        int idx = m_grid->findByKey(address);
        if (idx >= 0 && customName.empty() && !title.empty()) {
            m_grid->setItemTitle(static_cast<size_t>(idx), title);
        }
        setStatus(address, I18n::tr("ServersPage", "Online"), clients, true);
        filter();

        if (obj.contains("thumbnail") && obj["thumbnail"].is_string() &&
            Util::startsWith(obj["thumbnail"].get<std::string>(), "/api/server/thumbnail")) {
            fetchThumbnail(address, address + "/api/server/thumbnail", true);
        }
    });
}

void ServersPage::probeCode(const std::string &address) {
    if (!m_pending.insert(address).second) return;
    auto tunnel = Tunnel::find(Tunnel::code(address));
    m_activeTunnels.push_back(tunnel);
    auto foundFlag = std::make_shared<bool>(false);
    std::weak_ptr<bool> weak = m_alive;

    tunnel->onSaid = [this, weak, address, foundFlag](const std::string &word, const std::string &rest) {
        if (weak.expired()) return;
        if (word == "found") {
            *foundFlag = true;
            auto obj = nlohmann::json::parse(rest, nullptr, false);
            if (obj.is_object()) showFound(address, obj);
        }
    };
    tunnel->onEnded = [this, weak, address, foundFlag, tunnel]() {
        if (weak.expired()) return;
        m_pending.erase(address);
        if (!*foundFlag) {
            setStatus(address, I18n::tr("ServersPage", "Offline"));
        }
        m_activeTunnels.erase(std::remove(m_activeTunnels.begin(), m_activeTunnels.end(), tunnel),
                              m_activeTunnels.end());
    };
}

void ServersPage::showFound(const std::string &address, const nlohmann::json &info) {
    std::string title = Util::sanitizeTitle(JsonUtil::get(info, "title", ""), 40);
    std::vector<std::string> clients = Tunnel::clients(info);

    auto list = Settings::servers();
    bool changed = false;
    std::string customName;
    for (auto &s : list) {
        if (s.address != address) continue;
        customName = s.name;
        if (!title.empty() && s.title != title) { s.title = title; changed = true; }
        if (s.clients != clients) { s.clients = clients; changed = true; }
        break;
    }
    if (changed) Settings::setServers(list);

    int idx = m_grid->findByKey(address);
    if (idx >= 0 && customName.empty() && !title.empty()) {
        m_grid->setItemTitle(static_cast<size_t>(idx), title);
    }
    setStatus(address, I18n::tr("ServersPage", "Online"), clients, true);
    filter();
}

void ServersPage::probeThrough(const std::string &address, const std::string &base, int world) {
    std::string url = base + "/api/server";
    if (world > 0) url += "?world=" + std::to_string(world);

    HttpRequest req;
    req.url = url;
    req.timeoutMs = 8000;
    req.maxResponseBytes = 4096;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, address, base, world](HttpResponse res) {
        if (weak.expired() || res.status != 200) return;
        auto obj = nlohmann::json::parse(res.body, nullptr, false);
        if (!obj.is_object()) return;
        std::string thumb = JsonUtil::get(obj, "thumbnail", "");
        if (Util::startsWith(thumb, "/api/server/thumbnail")) {
            std::string thumbUrl = base + "/api/server/thumbnail";
            if (world > 0) thumbUrl += "?world=" + std::to_string(world);
            fetchThumbnail(address, thumbUrl, true);
        }
    });
}

void ServersPage::fetchThumbnail(const std::string &address, const std::string &url, bool saveToSettings) {
    HttpRequest req;
    req.url = url;
    req.timeoutMs = 8000;
    req.maxResponseBytes = DownloadLimit;
    req.followRedirects = false;

    std::weak_ptr<bool> weak = m_alive;
    Http::async(std::move(req), [this, weak, address, saveToSettings](HttpResponse res) {
        if (weak.expired() || !res.ok()) return;
        std::string png = ImageUtil::normalizeServerThumbnail(res.body);
        if (png.empty()) return;
        m_thumbnails[address] = png;

        if (saveToSettings) {
            auto list = Settings::servers();
            for (auto &s : list) {
                if (s.address == address) {
                    s.thumbnail = png;
                    Settings::setServers(list);
                    break;
                }
            }
        }

        int idx = m_grid->findByKey(address);
        if (idx >= 0) {
            if (auto pb = ImageUtil::decodeAny(png)) {
                m_grid->setItemPixbuf(static_cast<size_t>(idx), std::move(pb));
            }
        }
    });
}

void ServersPage::keepServer(const std::string &name, const std::string &address) {
    auto list = Settings::servers();
    bool updated = false;
    for (auto &s : list) {
        if (s.address == address) {
            if (!name.empty()) s.name = name;
            updated = true;
            break;
        }
    }
    if (!updated) {
        GameServer gs;
        gs.name = name;
        gs.address = address;
        list.push_back(std::move(gs));
    }
    Settings::setServers(list);
    Settings::setCurrentServer(address);
    setPublicTab(false);
    m_grid->selectByKey(address, true);
}

void ServersPage::addServerDialog() {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("ServersPage", "Add server").c_str(), parentWindow(),
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("ServersPage", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("ServersPage", "Add").c_str(), GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 380, -1);
    GtkWidget *addBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
    GtkUtil::addClass(addBtn, "primary");
    gtk_widget_set_sensitive(addBtn, FALSE);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_box_pack_start(GTK_BOX(area), grid, TRUE, TRUE, 0);

    GtkWidget *nameEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(nameEntry), 40);
    gtk_entry_set_placeholder_text(GTK_ENTRY(nameEntry), I18n::tr("ServersPage", "Optional name").c_str());
    GtkWidget *addrEntry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(addrEntry),
                                   I18n::tr("ServersPage", "192.168.1.20 or example.com").c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(addrEntry), TRUE);
    gtk_widget_set_hexpand(nameEntry, TRUE);
    gtk_widget_set_hexpand(addrEntry, TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);

    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServersPage", "Name:")), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), nameEntry, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), GtkUtil::makeLabel(I18n::tr("ServersPage", "Address:")), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), addrEntry, 1, 1, 1, 1);

    g_signal_connect(addrEntry, "changed", G_CALLBACK(+[](GtkEditable *e, gpointer btn) {
        bool nonEmpty = !Util::trim(gtk_entry_get_text(GTK_ENTRY(e))).empty();
        gtk_widget_set_sensitive(GTK_WIDGET(btn), nonEmpty ? TRUE : FALSE);
    }), addBtn);

    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(addrEntry);

    for (;;) {
        if (gtk_dialog_run(GTK_DIALOG(dlg)) != GTK_RESPONSE_ACCEPT) break;
        std::string name = Util::trim(gtk_entry_get_text(GTK_ENTRY(nameEntry)));
        std::string entered = Util::trim(gtk_entry_get_text(GTK_ENTRY(addrEntry)));
        if (entered.empty()) continue;

        if (entered.find('.') == std::string::npos && entered.find(':') == std::string::npos) {
            std::string code = Tunnel::normalize(entered);
            if (!code.empty()) {
                gtk_widget_destroy(dlg);
                keepServer(name, Tunnel::address(code));
                return;
            }
        }

        bool hasScheme = entered.find("://") != std::string::npos;
        std::string testUrl = hasScheme ? entered : ("http://" + entered);
        std::string canonical = GameServer::addressOf(testUrl);
        if (canonical.empty()) {
            GtkUtil::warningBox(GTK_WINDOW(dlg), I18n::tr("ServersPage", "Add server"),
                                I18n::tr("ServersPage", "Please enter a valid server address."));
            continue;
        }

        if (hasScheme) {
            gtk_widget_destroy(dlg);
            keepServer(name, canonical);
            return;
        }

        // Probe candidates sequentially
        gtk_widget_set_sensitive(nameEntry, FALSE);
        gtk_widget_set_sensitive(addrEntry, FALSE);
        gtk_widget_set_sensitive(addBtn, FALSE);
        gtk_button_set_label(GTK_BUTTON(addBtn), I18n::tr("ServersPage", "Checking...").c_str());

        auto cands = addressCandidates(entered);
        std::string resolved = cands.empty() ? canonical : cands.front();
        for (const auto &c : cands) {
            HttpRequest req;
            req.url = c + "/api/server";
            req.timeoutMs = 3000;
            req.maxResponseBytes = 4096;
            req.followRedirects = false;
            HttpResponse res = Http::syncUi(req);
            if (res.status == 200 && nlohmann::json::parse(res.body, nullptr, false).is_object()) {
                resolved = c;
                break;
            }
        }
        gtk_widget_destroy(dlg);
        keepServer(name, resolved);
        return;
    }
    gtk_widget_destroy(dlg);
}

void ServersPage::joinWithCodeDialog() {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        I18n::tr("ServersPage", "Join with code").c_str(), parentWindow(),
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("ServersPage", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("ServersPage", "Join").c_str(), GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 380, -1);
    GtkWidget *joinBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
    GtkUtil::addClass(joinBtn, "primary");
    gtk_widget_set_sensitive(joinBtn, FALSE);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 8);

    GtkWidget *hint = GtkUtil::makeLabel(
        I18n::tr("ServersPage", "Enter the 6-character code shared by the host:"), true);
    GtkWidget *entry = gtk_entry_new();
    GtkUtil::addClass(entry, "join-code-entry");
    gtk_entry_set_alignment(GTK_ENTRY(entry), 0.5f);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "ABC-DEF");
    gtk_entry_set_max_length(GTK_ENTRY(entry), 7);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);

    gtk_box_pack_start(GTK_BOX(area), hint, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), entry, FALSE, FALSE, 0);

    bool updating = false;
    struct State { GtkWidget *joinBtn; bool *updating; };
    State st{joinBtn, &updating};

    g_signal_connect(entry, "changed", G_CALLBACK(+[](GtkEditable *e, gpointer data) {
        auto *s = static_cast<State *>(data);
        if (*s->updating) return;
        std::string raw = gtk_entry_get_text(GTK_ENTRY(e));
        std::string clean;
        for (char c : raw) {
            if (std::isalnum(static_cast<unsigned char>(c))) {
                clean.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
                if (clean.size() >= 6) break;
            }
        }
        std::string formatted = clean.size() > 3 ? (clean.substr(0, 3) + "-" + clean.substr(3)) : clean;
        if (formatted != raw) {
            *s->updating = true;
            gtk_entry_set_text(GTK_ENTRY(e), formatted.c_str());
            gtk_editable_set_position(e, -1);
            *s->updating = false;
        }
        bool ok = !Tunnel::normalize(clean).empty();
        gtk_widget_set_sensitive(s->joinBtn, ok ? TRUE : FALSE);
    }), &st);

    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(entry);

    std::string code;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        code = Tunnel::normalize(gtk_entry_get_text(GTK_ENTRY(entry)));
    }
    gtk_widget_destroy(dlg);

    if (!code.empty()) {
        std::string addr = Tunnel::address(code);
        keepServer({}, addr);
        gtk_entry_set_text(GTK_ENTRY(m_searchEntry), "");
        m_grid->selectByKey(addr, true);
        clickJoin();
    }
}

void ServersPage::removeSelectedServer() {
    if (m_publicTab) return;
    std::string addr = selectedAddress();
    if (addr.empty()) return;
    if (!GtkUtil::questionBox(
            parentWindow(), I18n::tr("ServersPage", "Remove server"),
            I18n::fmt(I18n::tr("ServersPage", "Remove \"%1\" from your servers?"), titleOf(addr)),
            I18n::tr("ServersPage", "Remove"), I18n::tr("ServersPage", "Cancel"), false)) {
        return;
    }
    auto list = Settings::servers();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const GameServer &s) { return s.address == addr; }),
               list.end());
    Settings::setServers(list);
    if (Settings::currentServer() == addr) Settings::setCurrentServer({});
    load();
    refresh();
}

void ServersPage::copyAddress() {
    std::string addr = selectedAddress();
    if (!addr.empty()) GtkUtil::copyText(sharedAddress(addr));
}

void ServersPage::showContextMenu(int idx, GdkEventButton *event) {
    if (idx < 0) return;
    GtkWidget *menu = gtk_menu_new();
    GtkUtil::addMenuItem(menu, I18n::tr("ServersPage", "Join"), [this]() { clickJoin(); }, m_canJoin);
    GtkUtil::addMenuItem(menu, I18n::tr("ServersPage", "Copy address"), [this]() { copyAddress(); });
    if (m_publicTab) {
        GtkUtil::addMenuItem(menu, I18n::tr("ServersPage", "Save to my servers"),
                             [this]() { saveSelectedToMyServers(); }, canSaveSelected());
    } else {
        GtkUtil::addMenuSeparator(menu);
        GtkUtil::addMenuItem(menu, I18n::tr("ServersPage", "Remove..."), [this]() { removeSelectedServer(); });
    }
    GtkUtil::popupMenu(menu, event);
}
