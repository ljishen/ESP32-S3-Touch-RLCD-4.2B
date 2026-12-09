#include "svc/notify.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>

#include "hal/hal.h"
#include "svc/clock.h"
#include "svc/settings.h"

namespace svc::notify {

namespace {

// A banner nobody showed for this long is stale; keep only the newest ones.
constexpr size_t kMaxQueued = 8;

struct Entry {
    LiveActivity activity;
    std::function<std::string()> updater;
};

std::mutex gMutex;
std::deque<Banner> gBanners;
std::vector<Entry> gActivities;  // most recently started first
std::atomic<uint32_t> gVersion{0};

void changed() {
    gVersion.fetch_add(1);
    hal::wakeUi();
}

}  // namespace

void begin() {
    {
        std::lock_guard lock(gMutex);
        gBanners.clear();
        gActivities.clear();
    }
    changed();
}

void post(Banner banner) {
    {
        std::lock_guard lock(gMutex);
        if (gBanners.size() == kMaxQueued) gBanners.pop_front();
        gBanners.push_back(std::move(banner));
    }
    changed();
}

bool popBanner(Banner& out) {
    {
        std::lock_guard lock(gMutex);
        if (gBanners.empty()) return false;
        out = std::move(gBanners.front());
        gBanners.pop_front();
    }
    changed();
    return true;
}

void setActivity(Activity kind, std::string icon, std::string text,
                 std::function<std::string()> updater) {
    {
        std::lock_guard lock(gMutex);
        Entry entry{{kind, std::move(icon), std::move(text)}, std::move(updater)};
        const auto it = std::find_if(gActivities.begin(), gActivities.end(),
                                     [kind](const Entry& e) { return e.activity.kind == kind; });
        if (it != gActivities.end()) {
            *it = std::move(entry);  // keeps its place: an update is not a new start
        } else {
            gActivities.insert(gActivities.begin(), std::move(entry));
        }
    }
    changed();
}

void clearActivity(Activity kind) {
    {
        std::lock_guard lock(gMutex);
        if (std::erase_if(gActivities, [kind](const Entry& e) { return e.activity.kind == kind; }) == 0) {
            return;
        }
    }
    changed();
}

Snapshot snapshot() {
    Snapshot out;
    std::vector<Entry> entries;
    {
        std::lock_guard lock(gMutex);
        entries = gActivities;
        out.pendingBanners = gBanners.size();
    }
    // Updaters call back into the service that owns the activity, which may itself
    // be posting here: run them only after the lock is released.
    for (Entry& entry : entries) {
        if (entry.updater) entry.activity.text = entry.updater();
        out.activities.push_back(std::move(entry.activity));
    }
    return out;
}

uint32_t version() {
    return gVersion.load();
}

bool quietNow() {
    namespace key = settings::key;
    if (settings::getBool(key::kDoNotDisturb)) return true;
    // Without a believable clock the schedule cannot be trusted either way.
    if (!settings::getBool(key::kDndScheduled) || !clock::valid()) return false;
    const core::DateTime local = clock::local();
    const int minute = local.hour * 60 + local.minute;
    const int from = settings::getInt(key::kDndFromMin);
    const int to = settings::getInt(key::kDndToMin);
    // A window such as 22:00..07:00 wraps past midnight, and one that ends when it
    // starts lasts the whole day (Settings shows its end as "next day").
    return from < to ? (minute >= from && minute < to) : (minute >= from || minute < to);
}

}  // namespace svc::notify
