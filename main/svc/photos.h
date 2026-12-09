// The picture library: built-in pictures, then the JPEG and PNG files in /sd/photos.
// Thread-safe. Pictures are 1-bit and ready to draw; card pictures are decoded on a
// worker, so their accessors return null first and the picture arrives with a
// version() bump and hal::wakeUi().
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gfx/canvas.h"

namespace svc::photos {

inline constexpr int kFullWidth = 400;
inline constexpr int kFullHeight = 300;
inline constexpr int kThumbWidth = 100;
inline constexpr int kThumbHeight = 75;
inline constexpr int kMaxCardPictures = 500;
inline constexpr int kFullCacheSize = 3;
inline constexpr int kThumbCacheSize = 60;

enum class Kind : uint8_t { BuiltIn, Card };

struct Item {
    std::string id;        // stable: "builtin:great_wave", "sd:IMG_0012.jpg"
    std::string title;     // artwork title in the current language, or the file name without extension
    std::string subtitle;  // artist and year for built-in pictures, empty otherwise
    Kind kind;
};

struct Picture {
    std::vector<uint8_t> bits;  // Bitmap layout
    uint16_t width;
    uint16_t height;
    gfx::Bitmap bitmap() const { return {bits.data(), width, height}; }
};
using PicturePtr = std::shared_ptr<const Picture>;

// Lists the built-in pictures and starts a scan of the card.
void begin();
// Lists the card again (on a worker). Call when the Photos app appears: this is how
// an inserted or removed card is noticed. Without a card only the built-ins remain.
void rescan();

int count();
// An out-of-range index gives an Item with an empty id.
Item item(int index);
int indexOf(const std::string& id);  // -1 if not in the library

// 100 x 75 and 400 x 300. Built-in pictures are returned at once. For a card picture
// the first call returns null and schedules the load; call again after version() changes.
PicturePtr thumbnail(int index);
PicturePtr full(int index);
// True once a card picture has turned out to be unreadable (it stays null).
bool failed(int index);

// Index of the picture chosen for StandBy (setting "sb_photo"), or of the first
// built-in when that picture is not in the library.
int standbyIndex();

// Bumped when the list changes and when a requested picture arrives or fails.
uint32_t version();

}  // namespace svc::photos
