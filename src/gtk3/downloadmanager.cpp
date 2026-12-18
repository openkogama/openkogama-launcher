#include "downloadmanager.h"
#include "settings.h"
#include "core/gtkutil.h"
#include "core/i18n.h"
#include "core/util.h"

#include <algorithm>

namespace {
constexpr unsigned int SettleDelayMs = 350;
constexpr int ActionWidth = 84;

std::string kindLabel(const std::string &kind) {
    if (kind == "map") return I18n::tr("DownloadManager", "Map");
    if (kind == "avatar") return I18n::tr("DownloadManager", "Avatar");
    if (kind == "item") return I18n::tr("DownloadManager", "Item");
    return I18n::tr("DownloadManager", "Model");
}
}

DownloadManager::~DownloadManager() {
    Util::cancelTimer(m_settleTimer);
    cancelAll();
}

int DownloadManager::addChangedListener(std::function<void()> cb) {
    int id = m_nextListenerId++;
    m_changedListeners[id] = std::move(cb);
    return id;
}

void DownloadManager::removeChangedListener(int id) {
    m_changedListeners.erase(id);
}

void DownloadManager::emitChanged() {
    auto copy = m_changedListeners;
    for (const auto &[_, cb] : copy) {
        if (cb) cb();
    }
}

int DownloadManager::enqueue(const ImportRequest &request, const std::string &thumbnailUrl,
                             const std::string &clientVersion) {
    DownloadEntry e;
    e.jobId = m_nextJobId++;
    e.request = request;
    e.thumbnailUrl = thumbnailUrl;
    e.clientVersion = clientVersion;
    e.state = DownloadEntry::Queued;
    m_entries.push_back(std::move(e));
    int id = m_entries.back().jobId;
    if (onJobAdded) onJobAdded(id);
    emitChanged();
    pump();
    return id;
}

void DownloadManager::cancel(int jobId) {
    for (auto &e : m_entries) {
        if (e.jobId != jobId) continue;
        if (e.state == DownloadEntry::Queued) {
            e.state = DownloadEntry::Cancelled;
            e.error.clear();
            if (onJobUpdated) onJobUpdated(jobId);
            emitChanged();
        } else if (e.state == DownloadEntry::Active) {
            e.state = DownloadEntry::Cancelled;
            e.error.clear();
            auto imp = e.importer;
            e.importer.reset();
            if (imp) imp->cancel();
            if (onJobUpdated) onJobUpdated(jobId);
            emitChanged();
        }
        return;
    }
}

void DownloadManager::cancelAll() {
    std::vector<int> ids;
    for (const auto &e : m_entries) {
        if (e.state == DownloadEntry::Queued || e.state == DownloadEntry::Active) {
            ids.push_back(e.jobId);
        }
    }
    for (int id : ids) cancel(id);
}

void DownloadManager::retry(int jobId) {
    for (auto &e : m_entries) {
        if (e.jobId != jobId) continue;
        if (e.state == DownloadEntry::Failed || e.state == DownloadEntry::Cancelled) {
            e.state = DownloadEntry::Queued;
            e.percent = 0;
            e.error.clear();
            e.importedId = 0;
            if (onJobUpdated) onJobUpdated(jobId);
            emitChanged();
            pump();
        }
        return;
    }
}

void DownloadManager::clearFinished() {
    auto it = std::remove_if(m_entries.begin(), m_entries.end(), [](const DownloadEntry &e) {
        return e.state == DownloadEntry::Completed || e.state == DownloadEntry::Failed ||
               e.state == DownloadEntry::Cancelled;
    });
    if (it != m_entries.end()) {
        m_entries.erase(it, m_entries.end());
        if (onListReset) onListReset();
        emitChanged();
    }
}

int DownloadManager::activeCount() const {
    int n = 0;
    for (const auto &e : m_entries) {
        if (e.state == DownloadEntry::Queued || e.state == DownloadEntry::Active) ++n;
    }
    return n;
}

int DownloadManager::queuedCount() const {
    int n = 0;
    for (const auto &e : m_entries) {
        if (e.state == DownloadEntry::Queued) ++n;
    }
    return n;
}

const DownloadEntry *DownloadManager::entryById(int jobId) const {
    for (const auto &e : m_entries) {
        if (e.jobId == jobId) return &e;
    }
    return nullptr;
}

bool DownloadManager::hasActiveKind(const std::string &kind) const {
    for (const auto &e : m_entries) {
        if (e.request.kind == kind &&
            (e.state == DownloadEntry::Queued || e.state == DownloadEntry::Active)) {
            return true;
        }
    }
    return false;
}

void DownloadManager::flushSettled() {
    Util::cancelTimer(m_settleTimer);
    auto pending = std::move(m_pendingSettle);
    m_pendingSettle.clear();
    for (const auto &[kind, lastId] : pending) {
        if (onBatchSettled) onBatchSettled(kind, lastId);
    }
}

void DownloadManager::pump() {
    for (size_t i = 0; i < m_entries.size() && m_running < MaxConcurrent; ++i) {
        if (m_entries[i].state == DownloadEntry::Queued) {
            startEntry(i);
        }
    }
}

void DownloadManager::startEntry(size_t idx) {
    DownloadEntry &entry = m_entries[idx];
    int jobId = entry.jobId;
    entry.state = DownloadEntry::Active;
    entry.percent = 0;
    entry.error.clear();
    m_running++;

    auto importer = std::make_shared<ContentImporter>(entry.clientVersion);
    entry.importer = importer;

    importer->onProgress = [this, jobId](int64_t done, int64_t total) {
        for (auto &e : m_entries) {
            if (e.jobId != jobId || e.state != DownloadEntry::Active) continue;
            int pct = total > 0 ? static_cast<int>(std::clamp<int64_t>((done * 100) / total, 0, 100)) : 0;
            if (pct != e.percent) {
                e.percent = pct;
                if (onJobUpdated) onJobUpdated(jobId);
                emitChanged();
            }
            break;
        }
    };

    importer->onFinished = [this, jobId](bool ok, const std::string &err, int importedId) {
        m_running = std::max(0, m_running - 1);
        std::string completedKind;
        std::string completedThumb;
        bool wasCompleted = false;

        for (auto &e : m_entries) {
            if (e.jobId != jobId) continue;
            e.importer.reset();
            if (e.state != DownloadEntry::Cancelled) {
                if (ok) {
                    e.state = DownloadEntry::Completed;
                    e.percent = 100;
                    e.importedId = importedId;
                    completedKind = e.request.kind;
                    completedThumb = e.thumbnailUrl;
                    if (e.request.kind == "map" && importedId > 0 && !e.request.published.empty()) {
                        Settings::setWorldPublishedDate(importedId, e.request.published);
                    }
                    wasCompleted = true;
                } else {
                    e.state = DownloadEntry::Failed;
                    e.error = err;
                }
            }
            if (onJobUpdated) onJobUpdated(jobId);
            emitChanged();
            break;
        }

        pump();

        if (wasCompleted) {
            if (onJobCompleted) onJobCompleted(completedKind, importedId, completedThumb);
            m_pendingSettle[completedKind] = importedId;
            if (!hasActiveKind(completedKind)) {
                flushSettled();
            } else if (m_settleTimer == 0) {
                m_settleTimer = Util::postAfterMs(SettleDelayMs, [this]() {
                    m_settleTimer = 0;
                    flushSettled();
                });
            }
        }
    };

    if (onJobUpdated) onJobUpdated(jobId);
    emitChanged();
    importer->start(entry.request);
}

// --- DownloadsPopup ---

DownloadsPopup::DownloadsPopup(DownloadManager *manager, GtkWidget *relativeTo)
    : m_manager(manager) {
    m_popover = gtk_popover_new(relativeTo);
    gtk_popover_set_position(GTK_POPOVER(m_popover), GTK_POS_BOTTOM);
    GtkUtil::addClass(m_popover, "downloads-popup");
    gtk_widget_set_size_request(m_popover, 380, -1);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(root), 8);
    gtk_container_add(GTK_CONTAINER(m_popover), root);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *title = GtkUtil::makeLabel(I18n::tr("DownloadsPopup", "Downloads"));
    GtkUtil::addClass(title, "bold-label");
    m_cancelAllBtn = GtkUtil::makeFlatIconButton(I18n::tr("DownloadsPopup", "Cancel all"));
    m_clearBtn = GtkUtil::makeFlatIconButton(I18n::tr("DownloadsPopup", "Clear"));
    gtk_box_pack_start(GTK_BOX(header), title, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(header), m_clearBtn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(header), m_cancelAllBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), header, FALSE, FALSE, 0);

    m_emptyLabel = GtkUtil::makeLabel(I18n::tr("DownloadsPopup", "No downloads yet."), true, 0.5f);
    GtkUtil::addClass(m_emptyLabel, "muted");
    gtk_widget_set_margin_top(m_emptyLabel, 18);
    gtk_widget_set_margin_bottom(m_emptyLabel, 18);
    gtk_box_pack_start(GTK_BOX(root), m_emptyLabel, FALSE, FALSE, 0);

    m_scrolled = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(m_scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(m_scrolled), 360);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(m_scrolled), TRUE);
    m_rowsBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_add(GTK_CONTAINER(m_scrolled), m_rowsBox);
    gtk_box_pack_start(GTK_BOX(root), m_scrolled, TRUE, TRUE, 0);

    g_signal_connect(m_cancelAllBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        static_cast<DownloadsPopup *>(data)->m_manager->cancelAll();
    }), this);
    g_signal_connect(m_clearBtn, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        static_cast<DownloadsPopup *>(data)->m_manager->clearFinished();
    }), this);

    m_listenerId = m_manager->addChangedListener([this]() { rebuild(); });
    rebuild();
}

DownloadsPopup::~DownloadsPopup() {
    if (m_manager && m_listenerId) m_manager->removeChangedListener(m_listenerId);
    if (m_popover) gtk_widget_destroy(m_popover);
}

void DownloadsPopup::setRelativeTo(GtkWidget *anchor) {
    if (m_popover) gtk_popover_set_relative_to(GTK_POPOVER(m_popover), anchor);
}

void DownloadsPopup::toggle() {
    if (!m_popover) return;
    if (gtk_widget_get_visible(m_popover)) {
        gtk_popover_popdown(GTK_POPOVER(m_popover));
    } else {
        rebuild();
        gtk_widget_show_all(m_popover);
        rebuild(); // restore visibility toggles after show_all
        gtk_popover_popup(GTK_POPOVER(m_popover));
    }
}

void DownloadsPopup::hide() {
    if (m_popover) gtk_popover_popdown(GTK_POPOVER(m_popover));
}

bool DownloadsPopup::isVisible() const {
    return m_popover && gtk_widget_get_visible(m_popover);
}

void DownloadsPopup::rebuild() {
    if (!m_manager || !m_rowsBox) return;
    const auto &entries = m_manager->entries();
    bool hasActive = m_manager->activeCount() > 0;
    bool hasFinished = static_cast<int>(entries.size()) > m_manager->activeCount();

    gtk_widget_set_visible(m_cancelAllBtn, hasActive ? TRUE : FALSE);
    gtk_widget_set_visible(m_clearBtn, hasFinished ? TRUE : FALSE);
    gtk_widget_set_visible(m_emptyLabel, entries.empty() ? TRUE : FALSE);
    gtk_widget_set_visible(m_scrolled, entries.empty() ? FALSE : TRUE);

    GtkUtil::clearContainer(m_rowsBox);

    // Show newest entries first
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        const auto &e = *it;
        if (it != entries.rbegin()) {
            gtk_box_pack_start(GTK_BOX(m_rowsBox), GtkUtil::makeSeparator(), FALSE, FALSE, 0);
        }
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        GtkUtil::addClass(row, "download-row");

        GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        std::string titleStr = e.request.name.empty() ? kindLabel(e.request.kind) : e.request.name;
        GtkWidget *nameLbl = GtkUtil::makeLabel(titleStr);
        gtk_label_set_ellipsize(GTK_LABEL(nameLbl), PANGO_ELLIPSIZE_END);
        gtk_widget_set_tooltip_text(nameLbl, titleStr.c_str());
        gtk_box_pack_start(GTK_BOX(top), nameLbl, TRUE, TRUE, 0);

        GtkWidget *actionBtn = nullptr;
        int jobId = e.jobId;
        using JobTarget = std::pair<DownloadsPopup *, int>;
        if (e.state == DownloadEntry::Queued || e.state == DownloadEntry::Active) {
            actionBtn = GtkUtil::makeButton(I18n::tr("DownloadsPopup", "Cancel"), false, ActionWidth);
            auto onCancel = +[](GtkButton *, gpointer data) {
                auto *p = static_cast<JobTarget *>(data);
                p->first->m_manager->cancel(p->second);
            };
            g_signal_connect_data(actionBtn, "clicked",
                                  G_CALLBACK(onCancel),
                                  new JobTarget(this, jobId),
                                  [](gpointer d, GClosure *) { delete static_cast<JobTarget *>(d); },
                                  static_cast<GConnectFlags>(0));
        } else if (e.state == DownloadEntry::Completed) {
            actionBtn = GtkUtil::makeButton(I18n::tr("DownloadsPopup", "Show"), false, ActionWidth);
            std::string kind = e.request.kind;
            int impId = e.importedId;
            auto *cb = new std::function<void()>([this, kind, impId]() {
                hide();
                if (onShowRequested) onShowRequested(kind, impId);
            });
            auto onShow = +[](GtkButton *, gpointer data) {
                (*static_cast<std::function<void()> *>(data))();
            };
            g_signal_connect_data(actionBtn, "clicked",
                                  G_CALLBACK(onShow),
                                  cb,
                                  [](gpointer d, GClosure *) { delete static_cast<std::function<void()> *>(d); },
                                  static_cast<GConnectFlags>(0));
        } else {
            actionBtn = GtkUtil::makeButton(I18n::tr("DownloadsPopup", "Retry"), false, ActionWidth);
            auto onRetry = +[](GtkButton *, gpointer data) {
                auto *p = static_cast<JobTarget *>(data);
                p->first->m_manager->retry(p->second);
            };
            g_signal_connect_data(actionBtn, "clicked",
                                  G_CALLBACK(onRetry),
                                  new JobTarget(this, jobId),
                                  [](gpointer d, GClosure *) { delete static_cast<JobTarget *>(d); },
                                  static_cast<GConnectFlags>(0));
        }
        gtk_box_pack_end(GTK_BOX(top), actionBtn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), top, FALSE, FALSE, 0);

        std::string statusText;
        bool isError = false;
        switch (e.state) {
        case DownloadEntry::Queued: statusText = I18n::tr("DownloadsPopup", "Queued"); break;
        case DownloadEntry::Active: statusText = std::to_string(e.percent) + "%"; break;
        case DownloadEntry::Completed: statusText = I18n::tr("DownloadsPopup", "Added"); break;
        case DownloadEntry::Cancelled: statusText = I18n::tr("DownloadsPopup", "Cancelled"); break;
        case DownloadEntry::Failed:
            statusText = e.error.empty() ? I18n::tr("DownloadsPopup", "Failed") : e.error;
            isError = true;
            break;
        }
        std::string line = kindLabel(e.request.kind) + " \xC2\xB7 " + statusText;
        GtkWidget *stLbl = GtkUtil::makeLabel(line, true);
        GtkUtil::addClass(stLbl, isError ? "error-text" : "muted");
        gtk_box_pack_start(GTK_BOX(row), stLbl, FALSE, FALSE, 0);

        if (e.state == DownloadEntry::Active) {
            GtkWidget *bar = gtk_progress_bar_new();
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), e.percent / 100.0);
            gtk_box_pack_start(GTK_BOX(row), bar, FALSE, FALSE, 0);
        }

        gtk_box_pack_start(GTK_BOX(m_rowsBox), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
    }
}
