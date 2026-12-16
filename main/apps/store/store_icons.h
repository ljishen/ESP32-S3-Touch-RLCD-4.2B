// The icons of the catalog's apps, for the Store's rows: fetched as the rows
// come on screen, by the SHA-256 the signed catalog gives icon.pbm, and kept
// until the store has a catalog without them. UI thread only.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include "core/app_manifest.h"
#include "gfx/canvas.h"
#include "svc/store_catalog.h"

namespace app::store {

class StoreIcons {
public:
    // One per app a catalog may list, and one for a fetch from the catalog
    // before, which keeps its slot until it ends.
    static constexpr size_t kSlots = svc::store::kMaxCatalogApps + 1;

    // The listing's icon, null until it has come. It stays where it is until
    // keepOnly() drops it, so a row holds the pointer across reloads.
    const gfx::Bitmap* find(const svc::store::Listing& listing) const;
    // Fetches it unless it is here, on its way or failed since retry(). One
    // fetch at a time: the rest wait for a later call.
    void want(const svc::store::Listing& listing);
    // The icons that failed are fetched again when next wanted.
    void retry();
    // Frees the slots of icons no listing of `catalog` has. Call it after
    // the rows were built from that catalog: no row points at them then.
    void keepOnly(const svc::store::Catalog& catalog);
    // Moves when an icon comes, for the screen to reload.
    uint32_t version() const { return version_; }

private:
    enum class State : uint8_t { Empty, Fetching, Ready, Failed };
    struct Slot {
        Slot() = default;
        Slot(const Slot&) = delete;  // `bitmap` points into the slot itself
        Slot& operator=(const Slot&) = delete;
        std::array<uint8_t, 32> sha256{};
        State state = State::Empty;
        uint8_t bits[core::kAppIconBitsBytes]{};
        gfx::Bitmap bitmap{bits, core::kAppIconSize, core::kAppIconSize};
    };
    // All slots in one allocation of about 23 KB, which goes to PSRAM. An
    // allocation under CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL (2048) goes to
    // internal RAM, which is what runs out first: one per icon would take
    // about as much of it.
    std::unique_ptr<std::array<Slot, kSlots>> slots_;
    bool fetching_ = false;
    uint32_t version_ = 0;

    Slot* slotOf(const std::array<uint8_t, 32>& sha256) const;
    void arrived(const std::array<uint8_t, 32>& sha256, const std::string& file);
};

// The one the Store's screens share. It outlives them, as a fetch may end
// after the Store has closed.
StoreIcons& icons();

}  // namespace app::store
