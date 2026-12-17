// Persistent key/value store and file systems.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace hal {

// Small settings, namespaced. Keys and namespaces are at most 15 characters.
namespace kv {
bool getInt(const char* ns, const char* key, int64_t& out);
bool setInt(const char* ns, const char* key, int64_t value);
bool getString(const char* ns, const char* key, std::string& out);  // also reads blobs
bool setString(const char* ns, const char* key, const std::string& value);
bool erase(const char* ns, const char* key);
bool eraseAll(const char* ns);
// Erases every namespace (factory reset).
bool wipe();
}  // namespace kv

// Two roots: "/data" (internal flash, always present) and "/sd" (card, may be absent).
// Use standard C/C++ file APIs on the path returned by path().
namespace fs {
// Maps a virtual path such as "/sd/music/a.mp3" to a path the C library can open.
std::string path(const std::string& virtualPath);
// Mounts the card if present. Cheap when already mounted. Returns whether it is mounted.
bool mountSd();
// Mounts the card and, while it lives, keeps that mount even when the card is pulled:
// a file open on it then fails to read, where unmounting would free what it reads through.
class SdReader {
public:
    SdReader();
    ~SdReader();
    SdReader(const SdReader&) = delete;
    SdReader& operator=(const SdReader&) = delete;
    explicit operator bool() const { return mounted_; }

private:
    bool mounted_;
};
struct Entry {
    std::string name;
    bool directory;
    uint32_t size;
};
bool list(const std::string& virtualDir, std::vector<Entry>& out);
struct Space {
    uint64_t totalBytes;
    uint64_t freeBytes;
};
bool space(const char* root, Space& out);
}  // namespace fs

}  // namespace hal
