#include "sys/shell/rules.h"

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

}  // namespace sys::shell
