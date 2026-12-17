// Settings in NVS, and the two FAT volumes: "/data" on the flash and "/sd" on
// the card. Both are registered with the VFS under those very names, so the
// virtual paths of hal::fs are the real ones.
#include <mutex>
#include <string>
#include <vector>

#include "ff.h"  // first: the diskio headers use its types without including it

#include "diskio_sdmmc.h"
#include "diskio_wl.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdmmc_cmd.h"
#include "wear_levelling.h"

#include "hal/storage.h"
#include "platform/esp32/board.h"

namespace {

const char* const kTag = "storage";

constexpr char kDataRoot[] = "/data";
constexpr char kSdRoot[] = "/sd";
constexpr int kPinSdClk = 38;
constexpr int kPinSdCmd = 21;
constexpr int kPinSdD0 = 39;

wl_handle_t dataVolume = WL_INVALID_HANDLE;
std::mutex sdMutex;
sdmmc_card_t* card;  // null while the card is not mounted
int sdReaders;       // SdReader objects alive

// A namespace opened for one operation. Nothing keeps a handle, so wipe() can
// take the partition away at any time.
class Namespace {
public:
    Namespace(const char* ns, nvs_open_mode_t mode) {
        const esp_err_t err = nvs_open(ns, mode, &handle_);
        open_ = err == ESP_OK;
        // A namespace nobody has written to yet does not exist; that is not an error.
        if (!open_ && err != ESP_ERR_NVS_NOT_FOUND) ESP_LOGW(kTag, "nvs_open(%s): %s", ns, esp_err_to_name(err));
    }
    ~Namespace() {
        if (open_) nvs_close(handle_);
    }
    explicit operator bool() const { return open_; }
    nvs_handle_t handle() const { return handle_; }
    // Type of the entry stored under `key`, NVS_TYPE_ANY if there is none.
    nvs_type_t typeOf(const char* key) const {
        nvs_type_t type = NVS_TYPE_ANY;
        return nvs_find_key(handle_, key, &type) == ESP_OK ? type : NVS_TYPE_ANY;
    }
    // Removes an entry of another type, so that a key never holds two entries.
    void dropUnless(const char* key, nvs_type_t wanted) const {
        const nvs_type_t type = typeOf(key);
        if (type != NVS_TYPE_ANY && type != wanted) nvs_erase_key(handle_, key);
    }
    bool commit(esp_err_t err, const char* what, const char* key) const {
        if (err == ESP_OK) err = nvs_commit(handle_);
        if (err != ESP_OK) ESP_LOGW(kTag, "%s(%s): %s", what, key, esp_err_to_name(err));
        return err == ESP_OK;
    }

private:
    nvs_handle_t handle_ = 0;
    bool open_ = false;
};

template <typename T, esp_err_t (*get)(nvs_handle_t, const char*, T*)>
bool readInt(nvs_handle_t handle, const char* key, int64_t& out) {
    T value = 0;
    if (get(handle, key, &value) != ESP_OK) return false;
    out = int64_t(value);
    return true;
}

bool onSd(const std::string& path) { return path.compare(0, 3, kSdRoot) == 0 && (path.size() == 3 || path[3] == '/'); }
bool onData(const std::string& path) {
    return path.compare(0, 5, kDataRoot) == 0 && (path.size() == 5 || path[5] == '/');
}

// The card answers a status request only while it is in the slot.
bool cardAlive() { return card && sdmmc_get_status(card) == ESP_OK; }

// "/sd/music" as FatFs names it: "<drive>:/music". Empty if the volume is not mounted.
std::string fatPath(const std::string& virtualPath) {
    int drive = -1;
    size_t rootLength = 0;
    if (onData(virtualPath) && dataVolume != WL_INVALID_HANDLE) {
        drive = ff_diskio_get_pdrv_wl(dataVolume);
        rootLength = sizeof(kDataRoot) - 1;
    } else if (onSd(virtualPath) && card) {
        drive = ff_diskio_get_pdrv_card(card);
        rootLength = sizeof(kSdRoot) - 1;
    }
    if (drive < 0 || drive > 9) return {};
    std::string path = {char('0' + drive), ':'};
    path += virtualPath.size() > rootLength ? virtualPath.substr(rootLength) : "/";
    return path;
}

}  // namespace

namespace board {

void storageInit() {
    // No erase-and-retry here, unlike the usual start-up code: the partition
    // holds the user's Wi-Fi credentials and settings, and a failed init of a
    // partition that worked yesterday is more likely a bug than corruption.
    const esp_err_t nvs = nvs_flash_init();
    if (nvs != ESP_OK) ESP_LOGE(kTag, "NVS is unusable, settings will not persist: %s", esp_err_to_name(nvs));

    esp_vfs_fat_mount_config_t config = {};
    config.format_if_mount_failed = true;  // first boot, or the partition held something else
    config.max_files = 4;
    config.allocation_unit_size = CONFIG_WL_SECTOR_SIZE;
    esp_err_t fat = esp_vfs_fat_spiflash_mount_rw_wl(kDataRoot, "storage", &config, &dataVolume);
    // A device updated over the air from the earlier LVGL firmware (v2, v3) keeps
    // its partition table, where the same 2 MB are a raw data partition called "assets". The
    // mount looks a partition up by label alone and formats what is not FAT.
    if (fat == ESP_ERR_NOT_FOUND) fat = esp_vfs_fat_spiflash_mount_rw_wl(kDataRoot, "assets", &config, &dataVolume);
    if (fat != ESP_OK) {
        dataVolume = WL_INVALID_HANDLE;
        ESP_LOGE(kTag, "%s is unavailable: %s", kDataRoot, esp_err_to_name(fat));
    }
}

}  // namespace board

namespace hal {

namespace kv {

// Settings written by earlier firmware used whatever integer width fitted, so
// every width reads back; new values are always 64-bit.
bool getInt(const char* ns, const char* key, int64_t& out) {
    const Namespace space(ns, NVS_READONLY);
    if (!space) return false;
    const nvs_handle_t h = space.handle();
    switch (space.typeOf(key)) {
        case NVS_TYPE_I64: return nvs_get_i64(h, key, &out) == ESP_OK;
        case NVS_TYPE_U64: return readInt<uint64_t, nvs_get_u64>(h, key, out);
        case NVS_TYPE_I32: return readInt<int32_t, nvs_get_i32>(h, key, out);
        case NVS_TYPE_U32: return readInt<uint32_t, nvs_get_u32>(h, key, out);
        case NVS_TYPE_I16: return readInt<int16_t, nvs_get_i16>(h, key, out);
        case NVS_TYPE_U16: return readInt<uint16_t, nvs_get_u16>(h, key, out);
        case NVS_TYPE_I8: return readInt<int8_t, nvs_get_i8>(h, key, out);
        case NVS_TYPE_U8: return readInt<uint8_t, nvs_get_u8>(h, key, out);
        default: return false;
    }
}

bool setInt(const char* ns, const char* key, int64_t value) {
    const Namespace space(ns, NVS_READWRITE);
    if (!space) return false;
    space.dropUnless(key, NVS_TYPE_I64);
    return space.commit(nvs_set_i64(space.handle(), key, value), "set", key);
}

bool getString(const char* ns, const char* key, std::string& out) {
    const Namespace space(ns, NVS_READONLY);
    if (!space) return false;
    const nvs_type_t type = space.typeOf(key);
    if (type != NVS_TYPE_STR && type != NVS_TYPE_BLOB) return false;
    const auto get = [&](char* data, size_t* size) {
        return type == NVS_TYPE_STR ? nvs_get_str(space.handle(), key, data, size)
                                    : nvs_get_blob(space.handle(), key, data, size);
    };
    size_t size = 0;
    if (get(nullptr, &size) != ESP_OK) return false;
    std::string value(size, '\0');
    if (get(value.data(), &size) != ESP_OK) return false;
    // A string is stored with its terminator.
    value.resize(type == NVS_TYPE_STR && size > 0 ? size - 1 : size);
    out = std::move(value);
    return true;
}

bool setString(const char* ns, const char* key, const std::string& value) {
    const Namespace space(ns, NVS_READWRITE);
    if (!space) return false;
    space.dropUnless(key, NVS_TYPE_STR);
    return space.commit(nvs_set_str(space.handle(), key, value.c_str()), "set", key);
}

bool erase(const char* ns, const char* key) {
    const Namespace space(ns, NVS_READWRITE);
    if (!space || space.typeOf(key) == NVS_TYPE_ANY) return false;
    return space.commit(nvs_erase_key(space.handle(), key), "erase", key);
}

bool eraseAll(const char* ns) {
    const Namespace space(ns, NVS_READWRITE);
    return space && space.commit(nvs_erase_all(space.handle()), "erase all", ns);
}

bool wipe() {
    nvs_flash_deinit();
    esp_err_t err = nvs_flash_erase();
    if (err == ESP_OK) err = nvs_flash_init();
    if (err != ESP_OK) ESP_LOGW(kTag, "wipe: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

}  // namespace kv

namespace fs {

std::string path(const std::string& virtualPath) { return virtualPath; }

static bool mountLocked() {
    if (cardAlive()) return true;
    if (card) {
        // Mounted but silent: the card was pulled out. Start over, in case another is in.
        if (sdReaders > 0) return false;
        esp_vfs_fat_sdcard_unmount(kSdRoot, card);
        card = nullptr;
    }

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.flags = SDMMC_HOST_FLAG_1BIT;  // only D0 is wired
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = gpio_num_t(kPinSdClk);
    slot.cmd = gpio_num_t(kPinSdCmd);
    slot.d0 = gpio_num_t(kPinSdD0);
    slot.width = 1;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_vfs_fat_mount_config_t config = {};
    config.max_files = 4;
    // An empty slot is the usual case and fails here; it is not worth a log line.
    if (esp_vfs_fat_sdmmc_mount(kSdRoot, &host, &slot, &config, &card) != ESP_OK) {
        card = nullptr;
        return false;
    }
    // The card stays powered through light sleep and must not see floating lines.
    for (const int pin : {kPinSdClk, kPinSdCmd, kPinSdD0}) board::keepInSleep(pin);
    return true;
}

bool mountSd() {
    const std::lock_guard lock(sdMutex);
    return mountLocked();
}

SdReader::SdReader() {
    const std::lock_guard lock(sdMutex);
    mounted_ = mountLocked();  // before it counts: its own hold must not keep a pulled card from being replaced
    ++sdReaders;
}

SdReader::~SdReader() {
    const std::lock_guard lock(sdMutex);
    --sdReaders;
}

// Reads the directory through FatFs instead of readdir() and stat(): FatFs
// returns the size with each name, where stat() would search the directory
// again for every entry.
bool list(const std::string& virtualDir, std::vector<Entry>& out) {
    out.clear();
    std::unique_lock lock(sdMutex, std::defer_lock);
    if (onSd(virtualDir)) lock.lock();
    const std::string dirPath = fatPath(virtualDir);
    FF_DIR dir;
    if (dirPath.empty() || f_opendir(&dir, dirPath.c_str()) != FR_OK) return false;
    FILINFO info;
    FRESULT result;
    while ((result = f_readdir(&dir, &info)) == FR_OK && info.fname[0] != '\0') {
        const bool directory = info.fattrib & AM_DIR;
        out.push_back({info.fname, directory, directory ? 0 : uint32_t(info.fsize)});
    }
    f_closedir(&dir);
    return result == FR_OK;
}

bool space(const char* root, Space& out) {
    const std::string name = root ? root : "";
    if (name != kDataRoot && name != kSdRoot) return false;
    std::unique_lock lock(sdMutex, std::defer_lock);
    if (name == kSdRoot) {
        lock.lock();
        if (!card) return false;
    }
    return esp_vfs_fat_info(name.c_str(), &out.totalBytes, &out.freeBytes) == ESP_OK;
}

}  // namespace fs

}  // namespace hal
