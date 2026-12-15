#pragma once

#include "contentimporter.h"
#include "links.h"

#include <gtk/gtk.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct DownloadEntry {
    enum State { Queued, Active, Completed, Failed, Cancelled };

    int jobId = 0;
    ImportRequest request;
    std::string thumbnailUrl;
    std::string clientVersion;
    State state = Queued;
    int percent = 0;
    std::string error;
    int importedId = 0;
    std::shared_ptr<ContentImporter> importer;
};

class DownloadManager {
public:
    static constexpr int MaxConcurrent = 3;

    DownloadManager() = default;
    ~DownloadManager();

    int enqueue(const ImportRequest &request, const std::string &thumbnailUrl, const std::string &clientVersion);
    void cancel(int jobId);
    void cancelAll();
    void retry(int jobId);
    void clearFinished();

    int activeCount() const;
    int runningCount() const { return m_running; }
    int queuedCount() const;
    const std::vector<DownloadEntry> &entries() const { return m_entries; }
    const DownloadEntry *entryById(int jobId) const;

    // Listener hooks (multiple listeners supported via simple IDs)
    int addChangedListener(std::function<void()> cb);
    void removeChangedListener(int id);

    std::function<void(int jobId)> onJobAdded;
    std::function<void(int jobId)> onJobUpdated;
    std::function<void()> onListReset;
    std::function<void(const std::string &kind, int importedId, const std::string &thumbnailUrl)> onJobCompleted;
    std::function<void(const std::string &kind, int lastImportedId)> onBatchSettled;

private:
    void pump();
    void startEntry(size_t idx);
    void emitChanged();
    void flushSettled();
    bool hasActiveKind(const std::string &kind) const;

    std::vector<DownloadEntry> m_entries;
    int m_nextJobId = 1;
    int m_running = 0;
    std::map<std::string, int> m_pendingSettle;
    unsigned int m_settleTimer = 0;

    int m_nextListenerId = 1;
    std::unordered_map<int, std::function<void()>> m_changedListeners;
};

class DownloadsPopup {
public:
    explicit DownloadsPopup(DownloadManager *manager, GtkWidget *relativeTo = nullptr);
    ~DownloadsPopup();

    void setRelativeTo(GtkWidget *anchor);
    void toggle();
    void hide();
    bool isVisible() const;

    std::function<void(const std::string &kind, int importedId)> onShowRequested;

private:
    void rebuild();

    DownloadManager *m_manager = nullptr;
    GtkWidget *m_popover = nullptr;
    GtkWidget *m_cancelAllBtn = nullptr;
    GtkWidget *m_clearBtn = nullptr;
    GtkWidget *m_emptyLabel = nullptr;
    GtkWidget *m_scrolled = nullptr;
    GtkWidget *m_rowsBox = nullptr;
    int m_listenerId = 0;
};
