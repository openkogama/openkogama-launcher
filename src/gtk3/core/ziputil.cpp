#include "core/ziputil.h"
#include "core/util.h"

#include <zip.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>

namespace fs = std::filesystem;

namespace {

std::string normalizeZipPath(std::string_view raw) {
    std::string s(raw);
    for (char &c : s) {
        if (c == '\\') c = '/';
    }
    while (!s.empty() && s.front() == '/') s.erase(s.begin());
    return s;
}

bool isSafeRelativePath(const std::string &norm) {
    if (norm.empty()) return false;
    if (norm.find(':') != std::string::npos) return false;
    auto parts = Util::split(norm, '/', true);
    if (parts.empty()) return false;
    for (const auto &p : parts) {
        if (p == "." || p == "..") return false;
    }
    return true;
}

} // namespace

ZipArchive::~ZipArchive() {
    close();
}

void ZipArchive::close() {
    if (m_zip) {
        zip_close(static_cast<zip_t *>(m_zip));
        m_zip = nullptr;
    }
    m_memCopy.clear();
}

bool ZipArchive::openFile(const std::string &path) {
    close();
    int err = 0;
    m_zip = zip_open(path.c_str(), ZIP_RDONLY, &err);
    return m_zip != nullptr;
}

bool ZipArchive::openMemory(std::string_view data) {
    close();
    m_memCopy.assign(data.data(), data.size());
    zip_error_t zerr;
    zip_error_init(&zerr);
    zip_source_t *src = zip_source_buffer_create(m_memCopy.data(), m_memCopy.size(), 0, &zerr);
    if (!src) {
        zip_error_fini(&zerr);
        return false;
    }
    m_zip = zip_open_from_source(src, ZIP_RDONLY, &zerr);
    if (!m_zip) {
        zip_source_free(src);
        zip_error_fini(&zerr);
        return false;
    }
    zip_error_fini(&zerr);
    return true;
}

std::vector<ZipEntry> ZipArchive::entries() const {
    std::vector<ZipEntry> out;
    if (!m_zip) return out;
    auto *z = static_cast<zip_t *>(m_zip);
    zip_int64_t count = zip_get_num_entries(z, 0);
    if (count <= 0) return out;
    out.reserve(static_cast<size_t>(count));
    for (zip_uint64_t i = 0; i < static_cast<zip_uint64_t>(count); ++i) {
        zip_stat_t st;
        if (zip_stat_index(z, i, 0, &st) != 0) continue;
        ZipEntry e;
        e.index = i;
        e.rawName = st.name ? st.name : "";
        e.normalizedName = normalizeZipPath(e.rawName);
        e.size = (st.valid & ZIP_STAT_SIZE) ? st.size : 0;
        e.isDir = !e.normalizedName.empty() && e.normalizedName.back() == '/';
        out.push_back(std::move(e));
    }
    return out;
}

bool ZipArchive::readEntry(uint64_t index, std::string &out) const {
    out.clear();
    if (!m_zip) return false;
    auto *z = static_cast<zip_t *>(m_zip);
    zip_stat_t st;
    if (zip_stat_index(z, index, 0, &st) != 0) return false;
    zip_file_t *zf = zip_fopen_index(z, index, 0);
    if (!zf) return false;
    if ((st.valid & ZIP_STAT_SIZE) && st.size > 0 && st.size < 512ULL * 1024ULL * 1024ULL) {
        out.reserve(static_cast<size_t>(st.size));
    }
    char buf[65536];
    for (;;) {
        zip_int64_t n = zip_fread(zf, buf, sizeof(buf));
        if (n > 0) {
            out.append(buf, static_cast<size_t>(n));
        } else if (n == 0) {
            break;
        } else {
            zip_fclose(zf);
            out.clear();
            return false;
        }
    }
    zip_fclose(zf);
    return true;
}

bool ZipArchive::extractAll(const std::string &destDir) const {
    if (!m_zip) return false;
    if (!Util::ensureDir(destDir)) return false;
    auto list = entries();

    // Collect implicit parent folders so directory entries never conflict with files
    std::set<std::string> folders;
    for (const auto &e : list) {
        std::string p = e.normalizedName;
        while (!p.empty() && p.back() == '/') p.pop_back();
        if (e.isDir && !p.empty()) folders.insert(p);
        size_t pos = p.find('/');
        while (pos != std::string::npos) {
            folders.insert(p.substr(0, pos));
            pos = p.find('/', pos + 1);
        }
    }

    for (const auto &e : list) {
        std::string p = e.normalizedName;
        while (!p.empty() && p.back() == '/') p.pop_back();
        if (p.empty()) continue;
        if (!isSafeRelativePath(p)) continue;

        fs::path target = fs::path(destDir) / p;
        if (e.isDir || folders.count(p) > 0) {
            Util::ensureDir(target.string());
            continue;
        }

        if (target.has_parent_path()) {
            Util::ensureDir(target.parent_path().string());
        }
        std::string content;
        if (!readEntry(e.index, content)) return false;
        std::ofstream f(target, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        if (!content.empty()) f.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!f.good()) return false;
    }
    return true;
}
