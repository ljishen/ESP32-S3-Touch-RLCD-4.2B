#include <algorithm>
#include <string>
#include <vector>

#include "core/collation.h"
#include "test.h"

namespace {

std::vector<std::string> sorted(std::vector<std::string> names) {
    std::stable_sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        return core::collation::key(a) < core::collation::key(b);
    });
    return names;
}

}  // namespace

TEST(collation_orders_hanzi_by_pinyin) {
    // ji suan qi, jia ju, ri li, shang dian, she zhi, shi zhong, tian qi, yin yue, zhao pian
    std::vector<std::string> want = {"计算器", "家居", "日历", "商店", "设置", "时钟", "天气", "音乐", "照片"};
    std::vector<std::string> shuffled = {"照片", "设置", "天气", "家居", "音乐", "日历", "时钟", "计算器", "商店"};
    CHECK(sorted(shuffled) == want);
}

TEST(collation_files_latin_and_hanzi_by_initial) {
    // A Latin name goes before the hanzi of its initial and after those of the one before.
    std::vector<std::string> want = {"2048", "Calculator", "calendar", "擦", "Deep", "地图", "Zoo", "坐", "~tilde", "丨"};
    std::vector<std::string> shuffled = {"丨", "坐", "~tilde", "地图", "Zoo", "擦", "calendar", "Deep", "2048",
                                         "Calculator"};
    CHECK(sorted(shuffled) == want);
}

TEST(collation_ignores_case_and_ranks_prefixes_first) {
    CHECK(core::collation::key("Notes") == core::collation::key("notes"));
    CHECK(core::collation::key("Note") < core::collation::key("notes"));
    CHECK(core::collation::key("") < core::collation::key("a"));
}

TEST(collation_table_is_sorted_and_whole) {
    using namespace core::collation;
    CHECK(std::is_sorted(kHanziCodes, kHanziCodes + kHanziCount));
    CHECK(std::adjacent_find(kHanziCodes, kHanziCodes + kHanziCount) == kHanziCodes + kHanziCount);
    std::vector<bool> seen(kHanziCount);
    for (int i = 0; i < kHanziCount; ++i) seen[kHanziRanks[i]] = true;
    CHECK(std::all_of(seen.begin(), seen.end(), [](bool s) { return s; }));
    CHECK_EQ(kInitials[0].rank, 0);
}
