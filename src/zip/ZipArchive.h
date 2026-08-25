#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace tts {

class ZipArchive {
public:
    ZipArchive() = default;
    ~ZipArchive();

    ZipArchive(const ZipArchive&) = delete;
    ZipArchive& operator=(const ZipArchive&) = delete;
    ZipArchive(ZipArchive&&) noexcept;
    ZipArchive& operator=(ZipArchive&&) noexcept;

    bool open(const std::string& path);
    void close();
    bool isOpen() const { return archive_ != nullptr; }

    // Returns names as stored in the archive.
    std::vector<std::string> names() const;

    // Case-insensitive lookup by basename first, then full path.
    std::string findEntry(const std::string& name) const;
    bool readEntry(const std::string& storedName, std::vector<uint8_t>& out) const;
    bool readAll(const std::string& logicalName, std::vector<uint8_t>& out) const {
        std::string e = findEntry(logicalName);
        return !e.empty() && readEntry(e, out);
    }
    bool contains(const std::string& logicalName) const { return !findEntry(logicalName).empty(); }

private:
    void buildIndex();

    void* archive_ = nullptr;  // zip_t*
    std::vector<std::string> storedNames_;
    std::map<std::string, std::string> byBasename_;  // lowercase basename -> stored name
    std::map<std::string, std::string> byFullName_;  // lowercase full name -> stored name
};

}  // namespace tts
