#pragma once

#include "core/http.h"
#include "core/util.h"

#include <gtk/gtk.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class EventEntryDialog {
public:
    EventEntryDialog(GtkWindow *parent, const std::string &eventTitle, std::optional<int64_t> endsUtc);
    ~EventEntryDialog();

    bool run();

private:
    void loadWorlds();
    void mapChosen(int index);
    void suggestName(const std::string &suggestion);
    void updatePictureLabel();
    void updateZipVisibility();
    void choosePicture();
    void choosePlugins();
    void setBusy(bool busy);
    void fail(const std::string &msg);
    void startSend();
    void collect(const std::string &mapBytes, const std::string &worldThumbnail);
    void uploadNextPart(size_t partIdx);
    int selectedWorldId() const;
    bool zipChosen() const;

    GtkWidget *m_dialog = nullptr;
    GtkWidget *m_mapCombo = nullptr;
    GtkWidget *m_zipHint = nullptr;
    GtkWidget *m_nameEntry = nullptr;
    GtkWidget *m_aboutView = nullptr;
    GtkWidget *m_teamEntry = nullptr;
    GtkWidget *m_builtEntry = nullptr;
    GtkWidget *m_playersEntry = nullptr;
    GtkWidget *m_picRowLabel = nullptr;
    GtkWidget *m_picRowBox = nullptr;
    GtkWidget *m_picBtn = nullptr;
    GtkWidget *m_picLabel = nullptr;
    GtkWidget *m_plugRowLabel = nullptr;
    GtkWidget *m_plugRowBox = nullptr;
    GtkWidget *m_plugBtn = nullptr;
    GtkWidget *m_plugLabel = nullptr;
    GtkWidget *m_progress = nullptr;
    GtkWidget *m_sendBtn = nullptr;

    std::string m_eventTitle;
    std::optional<int64_t> m_endsUtc;

    std::vector<int> m_comboValues; // >0 worldId, -1 ChooseFile, -2 ChosenFile, -3 ChooseZip
    std::vector<std::string> m_comboNames;
    int m_lastMapIdx = 0;
    bool m_updatingCombo = false;
    bool m_busy = false;
    bool m_accepted = false;

    std::string m_mapFile;
    bool m_isZip = false;
    std::string m_pictureFile;
    std::string m_pluginsFile;
    std::string m_suggestedName;

    std::vector<std::pair<std::string, std::string>> m_parts;
    int64_t m_totalBytes = 0;
    int64_t m_sentBytes = 0;
    std::shared_ptr<HttpHandle> m_http;
    Util::AliveToken m_alive = Util::makeAliveToken();
};
