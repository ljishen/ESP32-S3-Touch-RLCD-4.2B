
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "platform/host/host.h"
#include "sys/app.h"
#include "sys/shell/parts.h"
#include "test.h"

namespace stdfs = std::filesystem;

namespace {

const uint8_t kGlyphBits[30 * 4] = {};
const gfx::Bitmap kGlyph{kGlyphBits, 30, 30};

sys::AppInfo installed(const char* id) {
    return {.id = id, .nameZh = id, .nameEn = id, .glyph = &kGlyph, .makeRoot = nullptr, .drawIcon = nullptr,
            .dock = false};
}

std::string slurp(const std::string& path) {
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace

// The UI thread only hands the layout over: saves asked for while one waits for
// a worker share that one job, which writes the newest layout.
TEST(shell_home_saves_the_newest_layout_in_one_job) {
    std::string pattern = (stdfs::temp_directory_path() / "home-save-XXXXXX").string();
    std::string root = mkdtemp(pattern.data());
    stdfs::create_directories(root + "/data");
    host::reset();
    host::setStorageRoot(root);
    sys::setInstalledApps({});
    host::holdWorkers(true);
    {
        sys::shell::HomeView home;  // no home.json yet: the layout is new, and saved
        CHECK_EQ(host::heldWorkers(), size_t{1});
        sys::setInstalledApps({installed("test.one")});
        home.reload();
        sys::setInstalledApps({installed("test.one"), installed("test.two")});
        home.reload();
        CHECK_EQ(host::heldWorkers(), size_t{1});
        host::runHeldWorker();
        CHECK_EQ(host::heldWorkers(), size_t{0});
        std::string saved = slurp(root + "/data/home.json");
        CHECK(saved.find("\"test.two\"") != std::string::npos);
        // The job has ended: the next save queues a new one.
        sys::setInstalledApps({installed("test.two")});
        home.reload();
        CHECK_EQ(host::heldWorkers(), size_t{1});
        host::runHeldWorker();
        CHECK(slurp(root + "/data/home.json").find("\"test.one\"") == std::string::npos);
    }
    host::holdWorkers(false);
    sys::setInstalledApps({});
    std::error_code ec;
    stdfs::remove_all(root, ec);
}
