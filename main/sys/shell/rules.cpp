#include "sys/shell/rules.h"

#include <algorithm>
#include <climits>

namespace sys::shell {

size_t pillIndex(size_t count, uint32_t nowMs) {
    return count == 0 ? 0 : (nowMs / kPillRotateMs) % count;
}

bool shouldAutoLock(const LockInputs& in) {
    if (in.autoLockSeconds <= 0 || in.standby || in.setup) return false;
    if (in.touching || in.ringing || in.assistant) return false;
    return in.idleMs >= static_cast<uint32_t>(in.autoLockSeconds) * 1000u;
}

bool resolveDark(int appearance, bool hasForecast, bool daylight, int localHour) {
    if (appearance != 2) return appearance == 1;
    if (hasForecast) return !daylight;
    return localHour >= 19 || localHour < 7;
}

std::string assistantAppName(std::string_view zh, std::string_view en) {
    if (zh == en) return std::string(en);
    return std::string(zh) + ", " + std::string(en);
}

std::vector<std::string> installedForAssistant(const HomeLayout& home, std::vector<std::string> ids) {
    auto place = [&](const std::string& id) {
        int page = 0, slot = 0;
        return home.find(id, page, slot) ? page * HomeLayout::kColumns * HomeLayout::kRows + slot : INT_MAX;
    };
    std::stable_sort(ids.begin(), ids.end(), [&](const std::string& a, const std::string& b) { return place(a) < place(b); });
    if (ids.size() > kMaxAssistantInstalled) ids.resize(kMaxAssistantInstalled);
    return ids;
}

}  // namespace sys::shell
