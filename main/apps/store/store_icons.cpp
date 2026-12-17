#include "apps/store/store_icons.h"

#include <cstring>
#include <string>
#include <string_view>

#include "svc/store.h"

namespace app::store {

namespace {

const std::array<uint8_t, 32>& iconHash(const svc::store::Listing& listing) {
    return listing.files[svc::store::kIconFile].sha256;
}

}  // namespace

StoreIcons::Slot* StoreIcons::slotOf(const std::array<uint8_t, 32>& sha256) const {
    if (slots_ == nullptr) return nullptr;
    for (Slot& slot : *slots_) {
        if (slot.state != State::Empty && slot.sha256 == sha256) return &slot;
    }
    return nullptr;
}

const gfx::Bitmap* StoreIcons::find(const svc::store::Listing& listing) const {
    const Slot* slot = slotOf(iconHash(listing));
    return slot != nullptr && slot->state == State::Ready ? &slot->bitmap : nullptr;
}

StoreIcons::Slot* StoreIcons::freeSlot() {
    if (slots_ == nullptr) slots_ = std::make_unique<std::array<Slot, kSlots>>();
    // keepOnly() leaves the current catalog's icons and one on its way.
    for (Slot& slot : *slots_) {
        if (slot.state == State::Empty) return &slot;
    }
    return nullptr;
}

void StoreIcons::want(const svc::store::Listing& listing) {
    if (fetching_ || slotOf(iconHash(listing)) != nullptr) return;
    Slot* slot = freeSlot();
    if (slot == nullptr) return;
    slot->sha256 = iconHash(listing);
    slot->state = State::Fetching;
    fetching_ = true;
    svc::store::fetchIcon(listing, [sha256 = slot->sha256](std::string file) { icons().arrived(sha256, file); });
}

void StoreIcons::wantAll(const svc::store::Catalog& catalog) {
    if (fetching_ || catalog.icons.size == 0) return;
    if (bundleSha256_ == catalog.icons.sha256 && bundle_ != State::Empty) return;
    std::vector<svc::store::IconPiece> pieces;
    pieces.reserve(catalog.apps.size());
    for (const svc::store::Listing& listing : catalog.apps) {
        pieces.push_back({listing.iconAt, listing.files[svc::store::kIconFile]});
    }
    bundleSha256_ = catalog.icons.sha256;
    bundle_ = State::Fetching;
    fetching_ = true;
    svc::store::fetchIcons(catalog.icons, std::move(pieces),
                           [sha256 = bundleSha256_](std::string file, std::vector<svc::store::IconPiece> good) {
                               icons().arrivedAll(sha256, file, good);
                           });
}

void StoreIcons::arrivedAll(const std::array<uint8_t, 32>& sha256, const std::string& file,
                            const std::vector<svc::store::IconPiece>& pieces) {
    fetching_ = false;
    if (bundleSha256_ != sha256 || bundle_ != State::Fetching) return;
    // A failed download leaves every icon to want(), on its own.
    bundle_ = file.empty() ? State::Failed : State::Ready;
    bool any = false;
    for (const svc::store::IconPiece& piece : pieces) {
        Slot* slot = slotOf(piece.file.sha256);
        if (slot != nullptr && slot->state != State::Failed) continue;  // here, or on its way on its own
        if (slot == nullptr) slot = freeSlot();
        if (slot == nullptr) break;
        std::string_view bits = core::appIconBits(std::string_view(file).substr(piece.at, piece.file.size));
        slot->sha256 = piece.file.sha256;
        std::memcpy(slot->bits, bits.data(), bits.size());
        slot->state = State::Ready;
        any = true;
    }
    if (any) ++version_;
}

void StoreIcons::arrived(const std::array<uint8_t, 32>& sha256, const std::string& file) {
    fetching_ = false;
    Slot* slot = slotOf(sha256);
    if (slot == nullptr || slot->state != State::Fetching) return;
    std::string_view bits = core::appIconBits(file);
    if (bits.empty()) {
        // A failed download, or a file that matches the catalog's hash but is
        // no 30 x 30 PBM (the publisher's check would have refused it).
        slot->state = State::Failed;
        return;
    }
    std::memcpy(slot->bits, bits.data(), bits.size());
    slot->state = State::Ready;
    ++version_;
}

void StoreIcons::retry() {
    if (bundle_ == State::Failed) bundle_ = State::Empty;
    if (slots_ == nullptr) return;
    for (Slot& slot : *slots_) {
        if (slot.state == State::Failed) slot.state = State::Empty;
    }
}

void StoreIcons::keepOnly(const svc::store::Catalog& catalog) {
    // An icons.bin of another catalog, on its way too: arrivedAll() then
    // drops it, since its icons would take the slots of this catalog's.
    if (bundleSha256_ != catalog.icons.sha256) bundle_ = State::Empty;
    if (slots_ == nullptr) return;
    for (Slot& slot : *slots_) {
        // One on its way stays until it comes, so that arrived() finds it.
        if (slot.state == State::Empty || slot.state == State::Fetching) continue;
        bool listed = false;
        for (const svc::store::Listing& listing : catalog.apps) listed = listed || iconHash(listing) == slot.sha256;
        if (!listed) slot.state = State::Empty;
    }
}

StoreIcons& icons() {
    static StoreIcons cache;
    return cache;
}

}  // namespace app::store
