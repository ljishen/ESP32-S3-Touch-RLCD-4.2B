#include "svc/files.h"

#include <unistd.h>

#include <cstdio>

#include "hal/storage.h"

namespace svc::files {

namespace {

template <typename Bytes>
bool readInto(const std::string& path, size_t maxBytes, Bytes& out) {
    std::FILE* file = std::fopen(hal::fs::path(path).c_str(), "rb");
    if (file == nullptr) return false;
    out.clear();
    char chunk[512];
    size_t got = 0;
    bool fits = true;
    while (fits && (got = std::fread(chunk, 1, sizeof chunk, file)) > 0) {
        fits = out.size() + got <= maxBytes;
        if (fits) out.insert(out.end(), chunk, chunk + got);
    }
    const bool whole = fits && !std::ferror(file);
    std::fclose(file);
    return whole;
}

}  // namespace

bool read(const std::string& path, size_t maxBytes, std::string& out) { return readInto(path, maxBytes, out); }
bool read(const std::string& path, size_t maxBytes, std::vector<uint8_t>& out) { return readInto(path, maxBytes, out); }

bool write(const std::string& path, std::string_view data) {
    std::FILE* file = std::fopen(hal::fs::path(path).c_str(), "wb");
    if (file == nullptr) return false;
    const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
    return std::fclose(file) == 0 && written;
}

void removeTree(const std::string& dir) {
    std::vector<hal::fs::Entry> entries;
    hal::fs::list(dir, entries);
    for (const hal::fs::Entry& entry : entries) {
        const std::string child = dir + "/" + entry.name;
        if (entry.directory) removeTree(child);
        else std::remove(hal::fs::path(child).c_str());
    }
    ::rmdir(hal::fs::path(dir).c_str());
}

}  // namespace svc::files
