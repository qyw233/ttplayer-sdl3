#include "zip/ZipArchive.h"
#include "core/Log.h"
#include <zip.h>
#include <algorithm>
#include <cctype>
#include <filesystem>

namespace tts {

namespace {
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return (char)std::tolower(c);
    });
    return s;
}
}  // namespace

ZipArchive::~ZipArchive() { close(); }

ZipArchive::ZipArchive(ZipArchive&& o) noexcept {
    archive_ = o.archive_;
    o.archive_ = nullptr;
    storedNames_ = std::move(o.storedNames_);
    byBasename_ = std::move(o.byBasename_);
    byFullName_ = std::move(o.byFullName_);
}

ZipArchive& ZipArchive::operator=(ZipArchive&& o) noexcept {
    if (this != &o) {
        close();
        archive_ = o.archive_;
        o.archive_ = nullptr;
        storedNames_ = std::move(o.storedNames_);
        byBasename_ = std::move(o.byBasename_);
        byFullName_ = std::move(o.byFullName_);
    }
    return *this;
}

void ZipArchive::close() {
    if (archive_) {
        zip_close((zip_t*)archive_);
        archive_ = nullptr;
    }
    storedNames_.clear();
    byBasename_.clear();
    byFullName_.clear();
}

bool ZipArchive::open(const std::string& path) {
    close();
    int err = 0;
    zip_t* z = zip_open(path.c_str(), ZIP_RDONLY, &err);
    if (!z) {
        TTS_WARN("ZipArchive::open failed: %s (err=%d)", path.c_str(), err);
        return false;
    }
    archive_ = z;
    buildIndex();
    return true;
}

void ZipArchive::buildIndex() {
    storedNames_.clear();
    byBasename_.clear();
    byFullName_.clear();
    zip_t* z = (zip_t*)archive_;
    zip_int64_t n = zip_get_num_entries(z, 0);
    for (zip_int64_t i = 0; i < n; ++i) {
        const char* name = zip_get_name(z, (zip_uint64_t)i, ZIP_FL_ENC_GUESS);
        if (!name) continue;
        std::string stored = name;
        storedNames_.push_back(stored);
        std::string full = lower(stored);
        byFullName_[full] = stored;
        std::filesystem::path p(stored);
        std::string base = p.filename().string();
        byBasename_.try_emplace(lower(base), stored);
    }
}

std::vector<std::string> ZipArchive::names() const { return storedNames_; }

std::string ZipArchive::findEntry(const std::string& name) const {
    if (name.empty()) return {};
    auto it = byFullName_.find(lower(name));
    if (it != byFullName_.end()) return it->second;
    std::filesystem::path p(name);
    std::string base = p.filename().string();
    it = byBasename_.find(lower(base));
    if (it != byBasename_.end()) return it->second;
    return {};
}

bool ZipArchive::readEntry(const std::string& storedName, std::vector<uint8_t>& out) const {
    if (!archive_) return false;
    zip_t* z = (zip_t*)archive_;
    zip_int64_t idx = zip_name_locate(z, storedName.c_str(), ZIP_FL_ENC_GUESS);
    if (idx < 0) return false;
    zip_stat_t st{};
    if (zip_stat_index(z, (zip_uint64_t)idx, 0, &st) != 0 || !(st.valid & ZIP_STAT_SIZE)) {
        return false;
    }
    zip_file_t* f = zip_fopen_index(z, (zip_uint64_t)idx, 0);
    if (!f) return false;
    out.resize((size_t)st.size);
    zip_int64_t done = zip_fread(f, out.data(), out.size());
    zip_fclose(f);
    if (done != (zip_int64_t)st.size) {
        out.clear();
        return false;
    }
    return true;
}

}  // namespace tts
