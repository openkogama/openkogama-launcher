#include "installdialog.h"
#include "core/gtkutil.h"
#include "core/jsonutil.h"
#include "core/i18n.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <limits>
#include <set>

namespace {
enum Cols { COL_VERSION = 0, COL_RELEASED, COL_INDEX, COL_NUM };
}

std::vector<VersionInfo> InstallDialog::parse(const std::string &versionsJson) {
    std::vector<VersionInfo> out;
    auto doc = nlohmann::json::parse(versionsJson, nullptr, false);
    if (!doc.is_object() || !doc.contains("versions") || !doc["versions"].is_array()) return out;

    for (const auto &item : doc["versions"]) {
        if (!item.is_object()) continue;
        VersionInfo v;
        v.id = JsonUtil::get(item, "id", "");
        v.version = JsonUtil::get(item, "version", "");
        v.unityVersion = JsonUtil::get(item, "unityVersion", "");
        v.timestamp = JsonUtil::get(item, "timestamp", int64_t{0});
        v.il2cpp = JsonUtil::get(item, "il2cpp", false);
        v.zipSize = JsonUtil::get(item, "zipSize", int64_t{0});
        v.unpackedSize = JsonUtil::get(item, "unpackedSize", int64_t{0});
        v.sha256 = JsonUtil::get(item, "sha256", "");
        if (item.contains("urls") && item["urls"].is_array()) {
            for (const auto &u : item["urls"]) {
                if (u.is_string()) v.urls.push_back(u.get<std::string>());
            }
        }
        out.push_back(std::move(v));
    }
    return out;
}

int InstallDialog::yearOf(const VersionInfo &v) {
    if (v.timestamp <= 0) return 0;
    std::time_t t = static_cast<std::time_t>(v.timestamp);
    std::tm tm{};
    gmtime_r(&t, &tm);
    return tm.tm_year + 1900;
}

std::optional<VersionInfo> InstallDialog::bestForDate(const std::vector<VersionInfo> &versions,
                                                      const std::string &isoDate) {
    auto targetOpt = Util::parseIsoDateTime(isoDate);
    if (!targetOpt) return std::nullopt;
    int64_t targetTs = *targetOpt;
    std::time_t tt = static_cast<std::time_t>(targetTs);
    std::tm ttm{};
    gmtime_r(&tt, &ttm);
    int targetYear = ttm.tm_year + 1900;

    std::optional<VersionInfo> bestSameYear;
    std::optional<VersionInfo> bestClosest;
    int64_t bestDiff = std::numeric_limits<int64_t>::max();

    for (const auto &v : versions) {
        if (v.version.empty() || v.urls.empty() || v.timestamp <= 0) continue;
        int y = yearOf(v);
        if (y == targetYear) {
            if (!bestSameYear || v.timestamp > bestSameYear->timestamp) {
                bestSameYear = v;
            }
        }
        int64_t diff = std::llabs(v.timestamp - targetTs);
        if (diff < bestDiff) {
            bestDiff = diff;
            bestClosest = v;
        }
    }
    return bestSameYear ? bestSameYear : bestClosest;
}

InstallDialog::InstallDialog(GtkWindow *parent, const std::string &versionsJson)
    : m_versions(parse(versionsJson)) {
    m_dialog = gtk_dialog_new_with_buttons(
        I18n::tr("InstallDialog", "Add version").c_str(), parent,
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        I18n::tr("InstallDialog", "Cancel").c_str(), GTK_RESPONSE_CANCEL,
        I18n::tr("InstallDialog", "OK").c_str(), GTK_RESPONSE_OK,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(m_dialog), 760, 420);
    GtkUtil::setWindowIcon(GTK_WINDOW(m_dialog), "/install.png");

    m_okBtn = gtk_dialog_get_widget_for_response(GTK_DIALOG(m_dialog), GTK_RESPONSE_OK);
    GtkUtil::addClass(m_okBtn, "primary");

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(m_dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);

    GtkWidget *cols = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_box_pack_start(GTK_BOX(content), cols, TRUE, TRUE, 0);

    // Left column (2/3)
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_pack_start(GTK_BOX(cols), left, TRUE, TRUE, 0);

    m_searchEntry = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(m_searchEntry),
                                   I18n::tr("InstallDialog", "Search versions...").c_str());
    gtk_box_pack_start(GTK_BOX(left), m_searchEntry, FALSE, FALSE, 0);

    m_store = gtk_list_store_new(COL_NUM, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    m_filter = GTK_TREE_MODEL_FILTER(gtk_tree_model_filter_new(GTK_TREE_MODEL(m_store), nullptr));
    g_object_unref(m_store);

    gtk_tree_model_filter_set_visible_func(
        m_filter,
        [](GtkTreeModel *model, GtkTreeIter *iter, gpointer data) -> gboolean {
            auto *self = static_cast<InstallDialog *>(data);
            if (self->m_filterText.empty()) return TRUE;
            gchar *v = nullptr, *r = nullptr;
            gtk_tree_model_get(model, iter, COL_VERSION, &v, COL_RELEASED, &r, -1);
            bool match = (v && Util::containsI(v, self->m_filterText)) ||
                         (r && Util::containsI(r, self->m_filterText));
            g_free(v);
            g_free(r);
            return match ? TRUE : FALSE;
        },
        this, nullptr);

    m_treeView = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m_filter));
    g_object_unref(m_filter);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), GTK_SELECTION_MULTIPLE);

    auto addCol = [&](const std::string &title, int col) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(title.c_str(), r, "text", col, nullptr);
        gtk_tree_view_column_set_expand(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(m_treeView), c);
    };
    addCol(I18n::tr("InstallDialog", "Version"), COL_VERSION);
    addCol(I18n::tr("InstallDialog", "Released"), COL_RELEASED);

    GtkWidget *sc = gtk_scrolled_window_new(nullptr, nullptr);
    GtkUtil::addClass(sc, "bordered");
    gtk_container_add(GTK_CONTAINER(sc), m_treeView);
    gtk_box_pack_start(GTK_BOX(left), sc, TRUE, TRUE, 0);

    GtkWidget *nameRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    m_nameEntry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(nameRow), GtkUtil::makeLabel(I18n::tr("InstallDialog", "Name:")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(nameRow), m_nameEntry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(left), nameRow, FALSE, FALSE, 0);

    // Right column (1/3)
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_size_request(right, 230, -1);
    gtk_box_pack_start(GTK_BOX(cols), right, FALSE, FALSE, 0);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_box_pack_start(GTK_BOX(right), grid, FALSE, FALSE, 0);

    auto addRow = [&](int r, const std::string &k, GtkWidget *&valLbl) {
        GtkWidget *kl = GtkUtil::makeLabel(k);
        GtkUtil::addClass(kl, "muted");
        valLbl = GtkUtil::makeLabel("", true);
        gtk_widget_set_hexpand(valLbl, TRUE);
        gtk_grid_attach(GTK_GRID(grid), kl, 0, r, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), valLbl, 1, r, 1, 1);
    };
    addRow(0, I18n::tr("InstallDialog", "Version:"), m_versionVal);
    addRow(1, I18n::tr("InstallDialog", "Released:"), m_releasedVal);
    addRow(2, I18n::tr("InstallDialog", "Unity:"), m_unityVal);
    addRow(3, I18n::tr("InstallDialog", "Backend:"), m_backendVal);
    addRow(4, I18n::tr("InstallDialog", "Download:"), m_downloadVal);
    addRow(5, I18n::tr("InstallDialog", "Installed:"), m_installedVal);
    addRow(6, I18n::tr("InstallDialog", "SHA-256:"), m_shaVal);

    g_signal_connect(m_searchEntry, "search-changed", G_CALLBACK(+[](GtkSearchEntry *e, gpointer data) {
        auto *self = static_cast<InstallDialog *>(data);
        self->m_filterText = Util::trim(gtk_entry_get_text(GTK_ENTRY(e)));
        gtk_tree_model_filter_refilter(self->m_filter);
        self->updateDetails();
    }), this);

    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), "changed",
                     G_CALLBACK(+[](GtkTreeSelection *, gpointer data) {
                         static_cast<InstallDialog *>(data)->updateDetails();
                     }), this);

    g_signal_connect(m_treeView, "row-activated",
                     G_CALLBACK(+[](GtkTreeView *, GtkTreePath *, GtkTreeViewColumn *, gpointer data) {
                         auto *self = static_cast<InstallDialog *>(data);
                         if (!self->selectedVersions().empty()) {
                             gtk_dialog_response(GTK_DIALOG(self->m_dialog), GTK_RESPONSE_OK);
                         }
                     }), this);

    populate();
}

InstallDialog::~InstallDialog() {
    if (m_dialog) gtk_widget_destroy(m_dialog);
}

void InstallDialog::populate() {
    gtk_list_store_clear(m_store);
    for (size_t i = 0; i < m_versions.size(); ++i) {
        const auto &v = m_versions[i];
        std::string rel = v.timestamp > 0 ? Util::formatIsoDateDDMMYYYY(v.timestamp) : "";
        GtkTreeIter it;
        gtk_list_store_append(m_store, &it);
        gtk_list_store_set(m_store, &it,
                           COL_VERSION, v.version.c_str(),
                           COL_RELEASED, rel.c_str(),
                           COL_INDEX, static_cast<int>(i),
                           -1);
    }
    GtkTreeIter first;
    if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(m_filter), &first)) {
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView)), &first);
    }
    updateDetails();
}

std::vector<VersionInfo> InstallDialog::selectedVersions() const {
    if (!m_chosen.empty() && !m_dialog) return m_chosen;
    std::vector<int> indices;
    if (m_treeView) {
        GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(m_treeView));
        GtkTreeModel *model = nullptr;
        GList *rows = gtk_tree_selection_get_selected_rows(sel, &model);
        for (GList *it = rows; it != nullptr; it = it->next) {
            GtkTreeIter iter;
            if (gtk_tree_model_get_iter(model, &iter, static_cast<GtkTreePath *>(it->data))) {
                int idx = -1;
                gtk_tree_model_get(model, &iter, COL_INDEX, &idx, -1);
                if (idx >= 0 && static_cast<size_t>(idx) < m_versions.size()) indices.push_back(idx);
            }
        }
        g_list_free_full(rows, reinterpret_cast<GDestroyNotify>(gtk_tree_path_free));
    }
    std::sort(indices.begin(), indices.end());
    std::vector<VersionInfo> out;
    for (int idx : indices) out.push_back(m_versions[static_cast<size_t>(idx)]);
    return out;
}

VersionInfo InstallDialog::selectedVersion() const {
    auto list = m_chosen.empty() ? selectedVersions() : m_chosen;
    return list.empty() ? VersionInfo{} : list.front();
}

std::string InstallDialog::instanceName() const {
    std::string trimmed = Util::trim(m_chosenName);
    if (!trimmed.empty()) return trimmed;
    return selectedVersion().version;
}

void InstallDialog::updateDetails() {
    auto chosen = selectedVersions();
    gtk_widget_set_sensitive(m_okBtn, chosen.empty() ? FALSE : TRUE);

    if (chosen.empty()) {
        gtk_label_set_text(GTK_LABEL(m_versionVal), "");
        gtk_label_set_text(GTK_LABEL(m_releasedVal), "");
        gtk_label_set_text(GTK_LABEL(m_unityVal), "");
        gtk_label_set_text(GTK_LABEL(m_backendVal), "");
        gtk_label_set_text(GTK_LABEL(m_downloadVal), "");
        gtk_label_set_text(GTK_LABEL(m_installedVal), "");
        gtk_label_set_text(GTK_LABEL(m_shaVal), "");
        gtk_widget_set_sensitive(m_nameEntry, FALSE);
        return;
    }

    if (chosen.size() == 1) {
        const auto &v = chosen[0];
        gtk_widget_set_sensitive(m_nameEntry, TRUE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(m_nameEntry), v.version.c_str());
        gtk_label_set_text(GTK_LABEL(m_versionVal), v.version.c_str());
        gtk_label_set_text(GTK_LABEL(m_releasedVal),
                           v.timestamp > 0 ? Util::formatIsoDateDDMMYYYY(v.timestamp).c_str() : "");
        gtk_label_set_text(GTK_LABEL(m_unityVal), v.unityVersion.c_str());
        gtk_label_set_text(GTK_LABEL(m_backendVal), v.il2cpp ? "IL2CPP" : "Mono");
        gtk_label_set_text(GTK_LABEL(m_downloadVal), Util::formatBytes(v.zipSize).c_str());
        gtk_label_set_text(GTK_LABEL(m_installedVal), Util::formatBytes(v.unpackedSize).c_str());
        gtk_label_set_text(GTK_LABEL(m_shaVal), v.sha256.substr(0, std::min<size_t>(7, v.sha256.size())).c_str());
        return;
    }

    gtk_widget_set_sensitive(m_nameEntry, FALSE);
    gtk_label_set_text(GTK_LABEL(m_versionVal),
                       I18n::trn("InstallDialog", "%n version(s)", static_cast<int>(chosen.size())).c_str());

    std::string firstD = Util::formatIsoDateDDMMYYYY(chosen.front().timestamp);
    std::string lastD = Util::formatIsoDateDDMMYYYY(chosen.back().timestamp);
    std::string rangeD = (firstD == lastD) ? firstD : (lastD + " to " + firstD);
    gtk_label_set_text(GTK_LABEL(m_releasedVal), rangeD.c_str());

    std::vector<std::string> unities;
    std::set<std::string> seenU;
    std::vector<std::string> backends;
    std::set<std::string> seenB;
    int64_t totalDl = 0, totalInst = 0;
    for (const auto &v : chosen) {
        if (!v.unityVersion.empty() && seenU.insert(v.unityVersion).second) unities.push_back(v.unityVersion);
        std::string b = v.il2cpp ? "IL2CPP" : "Mono";
        if (seenB.insert(b).second) backends.push_back(b);
        totalDl += v.zipSize;
        totalInst += v.unpackedSize;
    }
    std::string unityText;
    if (unities.size() <= 3) {
        unityText = Util::join(unities, ", ");
    } else {
        unityText = unities[0] + ", " + unities[1] + ", " + unities[2] + " and " +
                    std::to_string(unities.size() - 3) + " more";
    }
    gtk_label_set_text(GTK_LABEL(m_unityVal), unityText.c_str());
    gtk_label_set_text(GTK_LABEL(m_backendVal), Util::join(backends, ", ").c_str());
    gtk_label_set_text(GTK_LABEL(m_downloadVal), Util::formatBytes(totalDl).c_str());
    gtk_label_set_text(GTK_LABEL(m_installedVal), Util::formatBytes(totalInst).c_str());
    gtk_label_set_text(GTK_LABEL(m_shaVal), "");
}

bool InstallDialog::run() {
    gtk_widget_show_all(m_dialog);
    if (gtk_dialog_run(GTK_DIALOG(m_dialog)) == GTK_RESPONSE_OK) {
        m_chosen = selectedVersions();
        m_chosenName = gtk_entry_get_text(GTK_ENTRY(m_nameEntry));
        return !m_chosen.empty();
    }
    return false;
}
