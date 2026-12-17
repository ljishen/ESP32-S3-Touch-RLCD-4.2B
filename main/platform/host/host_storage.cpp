// Simulator platform: key/value store in memory, file systems in a directory.
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <system_error>
#include <variant>

#include "hal/storage.h"
#include "platform/host/host.h"
#include "platform/host/internal.h"

namespace {

namespace stdfs = std::filesystem;

constexpr size_t kMaxNameLength = 15;  // the NVS limit the device enforces
constexpr uint64_t kDataBytes = 2ull * 1024 * 1024;
constexpr uint64_t kSdBytes = 8ull * 1024 * 1024 * 1024;

using Value = std::variant<int64_t, std::string>;
std::map<std::string, std::map<std::string, Value>> gKv;

std::string gRoot;       // "" until first used
std::string gOwnedRoot;  // temp directory created here, removed again on reset and exit
bool gSdPresent = true;
bool gSdMounted = false;

void removeOwnedRoot() {
    if (gOwnedRoot.empty()) return;
    std::error_code ec;
    stdfs::remove_all(gOwnedRoot, ec);
    gOwnedRoot.clear();
}

const std::string& root() {
    if (gRoot.empty()) {
        std::error_code ec;
        std::string pattern = (stdfs::temp_directory_path(ec) / "rlcd-host-XXXXXX").string();
        if (mkdtemp(pattern.data()) != nullptr) {
            static const bool registered = (std::atexit(removeOwnedRoot), true);
            (void)registered;
            gOwnedRoot = pattern;
            gRoot = pattern;
        } else {
            gRoot = ".";
        }
    }
    std::error_code ec;
    stdfs::create_directories(gRoot + "/data", ec);
    stdfs::create_directories(gRoot + "/sd", ec);
    return gRoot;
}

bool validName(const char* name) {
    return name != nullptr && name[0] != '\0' && std::strlen(name) <= kMaxNameLength;
}

const Value* find(const char* ns, const char* key) {
    if (!validName(ns) || !validName(key)) return nullptr;
    auto space = gKv.find(ns);
    if (space == gKv.end()) return nullptr;
    auto entry = space->second.find(key);
    return entry == space->second.end() ? nullptr : &entry->second;
}

bool onSd(const std::string& virtualPath) {
    return virtualPath == "/sd" || virtualPath.rfind("/sd/", 0) == 0;
}

uint64_t usedBytes(const std::string& dir) {
    uint64_t total = 0;
    std::error_code ec;
    for (stdfs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code sizeEc;
        if (it->is_regular_file(sizeEc)) total += it->file_size(sizeEc);
    }
    return total;
}

}  // namespace

namespace host {

void internal::resetStorage() {
    gKv.clear();
    removeOwnedRoot();
    gRoot.clear();
    gSdPresent = true;
    gSdMounted = false;
}

void setStorageRoot(const std::string& dir) {
    removeOwnedRoot();
    gRoot = dir;
}

void setSdPresent(bool present) {
    gSdPresent = present;
    if (!present) gSdMounted = false;
}

}  // namespace host

namespace hal {

namespace kv {

bool getInt(const char* ns, const char* key, int64_t& out) {
    const Value* value = find(ns, key);
    if (value == nullptr || !std::holds_alternative<int64_t>(*value)) return false;
    out = std::get<int64_t>(*value);
    return true;
}

bool setInt(const char* ns, const char* key, int64_t value) {
    if (!validName(ns) || !validName(key)) return false;
    gKv[ns][key] = value;
    return true;
}

bool getString(const char* ns, const char* key, std::string& out) {
    const Value* value = find(ns, key);
    if (value == nullptr || !std::holds_alternative<std::string>(*value)) return false;
    out = std::get<std::string>(*value);
    return true;
}

bool setString(const char* ns, const char* key, const std::string& value) {
    if (!validName(ns) || !validName(key)) return false;
    gKv[ns][key] = value;
    return true;
}

bool erase(const char* ns, const char* key) {
    if (find(ns, key) == nullptr) return false;
    gKv[ns].erase(key);
    return true;
}

bool eraseAll(const char* ns) {
    if (!validName(ns)) return false;
    gKv.erase(ns);
    return true;
}

bool wipe() {
    gKv.clear();
    return true;
}

}  // namespace kv

namespace fs {

std::string path(const std::string& virtualPath) {
    return root() + virtualPath;
}

bool mountSd() {
    gSdMounted = gSdPresent;
    return gSdMounted;
}

SdReader::SdReader() : mounted_(mountSd()) {}
SdReader::~SdReader() = default;

bool list(const std::string& virtualDir, std::vector<Entry>& out) {
    out.clear();
    if (onSd(virtualDir) && !gSdMounted) return false;
    std::error_code ec;
    stdfs::directory_iterator it(path(virtualDir), ec);
    if (ec) return false;
    for (stdfs::directory_iterator end; !ec && it != end; it.increment(ec)) {
        std::error_code entryEc;
        const bool directory = it->is_directory(entryEc);
        const uint64_t size = directory ? 0 : it->file_size(entryEc);
        out.push_back({it->path().filename().string(), directory, static_cast<uint32_t>(size)});
    }
    return !ec;
}

bool space(const char* rootName, Space& out) {
    const std::string name = rootName != nullptr ? rootName : "";
    if (name != "/data" && name != "/sd") return false;
    if (name == "/sd" && !gSdMounted) return false;
    const uint64_t total = name == "/data" ? kDataBytes : kSdBytes;
    const uint64_t used = usedBytes(path(name));
    out = {total, used < total ? total - used : 0};
    return true;
}

}  // namespace fs

}  // namespace hal
