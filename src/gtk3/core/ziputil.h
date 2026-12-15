#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct ZipEntry {
    uint64_t index = 0;
    std::string rawName;
    std::string normalizedName; // forward slashes, no leading slash
    uint64_t size = 0;
    bool isDir = false;
};

class ZipArchive {
public:
    ZipArchive() = default;
    ~ZipArchive();
    ZipArchive(const ZipArchive &) = delete;
    ZipArchive &operator=(const ZipArchive &) = delete;

    bool openFile(const std::string &path);
    bool openMemory(std::string_view data);
    void close();

    bool isOpen() const { return m_zip != nullptr; }
    std::vector<ZipEntry> entries() const;
    bool readEntry(uint64_t index, std::string &out) const;

    // Extract entire archive safely to destDir (rejecting path traversal).
    bool extractAll(const std::string &destDir) const;

private:
    void *m_zip = nullptr;
    std::string m_memCopy;
};
