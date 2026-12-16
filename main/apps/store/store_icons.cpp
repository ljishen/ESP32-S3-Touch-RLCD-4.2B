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

void StoreIcons::want(const svc::store::Listing& listing) {
    if (fetching_ || slotOf(iconHash(listing)) != nullptr) return;
    if (slots_ == nullptr) slots_ = std::make_unique<std::array<Slot, kSlots>>();
    for (Slot& slot : *slots_) {
        if (slot.state != State::Empty) continue;
        // keepOnly() leaves the current catalog's icons and one on its way.
        slot.sha256 = iconHash(listing);
        slot.state = State::Fetching;
        fetching_ = true;
        svc::store::fetchIcon(listing, [sha256 = slot.sha256](std::string file) { icons().arrived(sha256, file); });
        return;
    }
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
    if (slots_ == nullptr) return;
    for (Slot& slot : *slots_) {
        if (slot.state == State::Failed) slot.state = State::Empty;
    }
}

void StoreIcons::keepOnly(const svc::store::Catalog& catalog) {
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
