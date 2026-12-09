#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/l10n.h"
#include "gfx/assets/photos.h"
#include "platform/host/host.h"
#include "svc/photos.h"
#include "svc/settings.h"
#include "sys/runtime.h"
#include "test.h"

namespace photos = svc::photos;
namespace stdfs = std::filesystem;

namespace {

const int kBuiltIns = gfx::assets::kPhotoCount;

std::string fixture(const std::string& name) {
    const std::string here = __FILE__;
    return here.substr(0, here.rfind('/')) + "/../fixtures/photos/" + name;
}

// A fresh card in a temp directory, removed when the test ends.
struct Card {
    std::string root;
    Card() {
        std::string pattern = (stdfs::temp_directory_path() / "photos-test-XXXXXX").string();
        root = mkdtemp(pattern.data());
        stdfs::create_directories(root + "/sd/photos");
        host::reset();
        host::setStorageRoot(root);
        host::setSdPresent(true);
        svc::settings::begin();
    }
    ~Card() {
        std::error_code ec;
        stdfs::remove_all(root, ec);
    }
    std::string path(const std::string& name) const { return root + "/sd/photos/" + name; }
    void add(const std::string& fixtureName, const std::string& as) const {
        stdfs::copy_file(fixture(fixtureName), path(as), stdfs::copy_options::overwrite_existing);
    }
    void touch(const std::string& name) const { std::ofstream(path(name)) << "x"; }
};

// The simulator runs the load inline, so the second call has the result.
photos::PicturePtr loadFull(int index) {
    CHECK(photos::full(index) == nullptr);
    return photos::full(index);
}
photos::PicturePtr loadThumb(int index) {
    CHECK(photos::thumbnail(index) == nullptr);
    return photos::thumbnail(index);
}

// Fraction of ink in a rectangle given in fractions of the picture.
double ink(const photos::Picture& picture, double x0, double y0, double x1, double y1) {
    const gfx::Bitmap bitmap = picture.bitmap();
    int count = 0;
    int total = 0;
    for (int y = static_cast<int>(y0 * bitmap.height); y < static_cast<int>(y1 * bitmap.height); ++y) {
        for (int x = static_cast<int>(x0 * bitmap.width); x < static_cast<int>(x1 * bitmap.width); ++x) {
            count += (bitmap.data[y * bitmap.stride() + x / 8] >> (7 - x % 8)) & 1;
            ++total;
        }
    }
    return static_cast<double>(count) / total;
}

// Every fixture is white with a black top-left quarter.
void checkScene(const photos::PicturePtr& picture, int width, int height) {
    CHECK(picture != nullptr);
    if (!picture) return;
    CHECK_EQ(static_cast<int>(picture->width), width);
    CHECK_EQ(static_cast<int>(picture->height), height);
    CHECK_EQ(picture->bits.size(), static_cast<size_t>((width + 7) / 8) * height);
    CHECK(ink(*picture, 0.05, 0.05, 0.45, 0.45) > 0.97);
    CHECK(ink(*picture, 0.55, 0.05, 0.95, 0.45) < 0.03);
    CHECK(ink(*picture, 0.05, 0.55, 0.45, 0.95) < 0.03);
    CHECK(ink(*picture, 0.55, 0.55, 0.95, 0.95) < 0.03);
}

}  // namespace

TEST(photos_builtins_unpack_to_their_checksums) {
    CHECK(kBuiltIns >= 8);
    for (int i = 0; i < kBuiltIns; ++i) {
        const gfx::assets::Photo& photo = gfx::assets::kPhotos[i];
        CHECK_EQ(photo.full.rawSize, 50u * 300u);
        CHECK_EQ(photo.thumb.rawSize, 13u * 75u);
        for (const gfx::assets::PackedImage* packed : {&photo.full, &photo.thumb}) {
            std::vector<uint8_t> raw(packed->rawSize);
            CHECK(gfx::assets::unpackPhoto(*packed, raw.data(), raw.size()));
            CHECK_EQ(gfx::assets::photoCrc32(raw.data(), raw.size()), packed->crc32);
            // Wrong buffer size and cut-off data are refused, not overrun.
            CHECK(!gfx::assets::unpackPhoto(*packed, raw.data(), raw.size() - 1));
            const gfx::assets::PackedImage cut{packed->data, packed->size / 2, packed->rawSize, packed->crc32};
            CHECK(!gfx::assets::unpackPhoto(cut, raw.data(), raw.size()));
        }
    }
    const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK_EQ(gfx::assets::photoCrc32(check, sizeof check), 0xCBF43926u);
}

TEST(photos_without_a_card_lists_the_builtins) {
    Card card;
    host::setSdPresent(false);
    photos::begin();
    CHECK_EQ(photos::count(), kBuiltIns);
    const photos::Item first = photos::item(0);
    CHECK_EQ(first.id, std::string("builtin:great_wave"));
    CHECK(first.kind == photos::Kind::BuiltIn);
    CHECK_EQ(first.title, std::string("神奈川冲浪里"));
    core::setLanguage(core::Language::English);
    CHECK_EQ(photos::item(0).title, std::string("The Great Wave off Kanagawa"));
    core::setLanguage(core::Language::Chinese);
    CHECK(!photos::item(0).subtitle.empty());
    CHECK(photos::item(-1).id.empty());
    CHECK(photos::item(kBuiltIns).id.empty());

    // Built-ins are ready on the first call and do not touch the version.
    const uint32_t before = photos::version();
    for (int i = 0; i < kBuiltIns; ++i) {
        const photos::PicturePtr full = photos::full(i);
        const photos::PicturePtr thumb = photos::thumbnail(i);
        CHECK(full && full->width == 400 && full->height == 300 && full->bits.size() == 15000u);
        CHECK(thumb && thumb->width == 100 && thumb->height == 75 && thumb->bits.size() == 975u);
    }
    CHECK_EQ(photos::version(), before);
    CHECK(photos::full(-1) == nullptr);
    CHECK(photos::thumbnail(kBuiltIns) == nullptr);
    CHECK_EQ(photos::standbyIndex(), 0);
}

TEST(photos_scan_filters_and_sorts_naturally) {
    Card card;
    for (const char* name : {"IMG_10.jpg", "IMG_9.JPG", "img_2.png", "IMG_0100.jpeg", "notes.txt", ".hidden.jpg",
                             "._IMG_9.JPG", "noextension"}) {
        card.touch(name);
    }
    stdfs::create_directories(card.path("album.jpg"));
    stdfs::create_directories(card.path("more"));
    card.touch("more/IMG_1.jpg");
    const uint32_t before = photos::version();
    photos::begin();
    CHECK(photos::version() != before);
    CHECK_EQ(photos::count(), kBuiltIns + 4);
    CHECK_EQ(photos::item(kBuiltIns + 0).id, std::string("sd:img_2.png"));
    CHECK_EQ(photos::item(kBuiltIns + 1).id, std::string("sd:IMG_9.JPG"));
    CHECK_EQ(photos::item(kBuiltIns + 2).id, std::string("sd:IMG_10.jpg"));
    CHECK_EQ(photos::item(kBuiltIns + 3).id, std::string("sd:IMG_0100.jpeg"));
    CHECK_EQ(photos::item(kBuiltIns + 1).title, std::string("IMG_9"));
    CHECK(photos::item(kBuiltIns + 1).kind == photos::Kind::Card);
    CHECK_EQ(photos::indexOf("sd:IMG_10.jpg"), kBuiltIns + 2);
    CHECK_EQ(photos::indexOf("sd:nothing.jpg"), -1);
}

TEST(photos_card_library_is_capped) {
    Card card;
    for (int i = 0; i < photos::kMaxCardPictures + 7; ++i) card.touch("p" + std::to_string(i) + ".jpg");
    photos::begin();
    CHECK_EQ(photos::count(), kBuiltIns + photos::kMaxCardPictures);
    CHECK_EQ(photos::item(kBuiltIns).id, std::string("sd:p0.jpg"));
    CHECK_EQ(photos::item(photos::count() - 1).id, std::string("sd:p499.jpg"));
}

TEST(photos_decode_jpeg_and_png) {
    Card card;
    const char* const names[] = {"12mp.jpg", "baseline.jpg", "grey.png", "progressive.jpg", "rgb.png", "rgba.png", "turned.jpg"};
    for (const char* name : names) card.add(name, name);
    photos::begin();
    CHECK_EQ(photos::count(), kBuiltIns + 7);
    for (int i = 0; i < 7; ++i) {
        const int index = kBuiltIns + i;
        CHECK_EQ(photos::item(index).id, std::string("sd:") + names[i]);
        const uint32_t before = photos::version();
        const photos::PicturePtr full = loadFull(index);
        CHECK(photos::version() != before);
        checkScene(full, 400, 300);
        checkScene(loadThumb(index), 100, 75);
        CHECK(!photos::failed(index));
    }
}

TEST(photos_unreadable_files_fail_once) {
    Card card;
    const char* const names[] = {"not_a_picture.jpg", "progressive_3mp.jpg", "truncated.jpg"};
    for (const char* name : names) card.add(name, name);
    card.touch("empty.png");
    photos::begin();
    CHECK_EQ(photos::count(), kBuiltIns + 4);
    for (int index = kBuiltIns; index < kBuiltIns + 4; ++index) {
        CHECK(!photos::failed(index));
        const uint32_t before = photos::version();
        CHECK(photos::full(index) == nullptr);
        CHECK(photos::version() != before);
        CHECK(photos::failed(index));
        // No retry on every redraw.
        const uint32_t after = photos::version();
        CHECK(photos::full(index) == nullptr);
        CHECK_EQ(photos::version(), after);
        CHECK(photos::thumbnail(index) == nullptr);
        CHECK(photos::thumbnail(index) == nullptr);
    }
    CHECK(!stdfs::exists(card.path(".thumbs/truncated.jpg.bin")));
}

TEST(photos_thumbnail_cache_on_the_card) {
    Card card;
    card.add("baseline.jpg", "a.jpg");
    photos::begin();
    const std::string cacheFile = card.path(".thumbs/a.jpg.bin");
    CHECK(!stdfs::exists(cacheFile));
    checkScene(loadThumb(kBuiltIns), 100, 75);
    CHECK(stdfs::exists(cacheFile));
    CHECK_EQ(stdfs::file_size(cacheFile), 12u + 975u);

    // Hit: mark the cached bits and see them come back after the memory cache is gone.
    {
        std::fstream file(cacheFile, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(12);
        file.put(static_cast<char>(0x5A));
    }
    photos::begin();
    photos::PicturePtr thumb = loadThumb(kBuiltIns);
    CHECK(thumb && thumb->bits[0] == 0x5A);

    // Miss: the picture changed (newer modification time), so it is decoded again
    // and the cache file rewritten.
    struct stat info {};
    CHECK_EQ(::stat(card.path("a.jpg").c_str(), &info), 0);
    const struct timeval times[2] = {{info.st_atime, 0}, {info.st_mtime + 60, 0}};
    CHECK_EQ(::utimes(card.path("a.jpg").c_str(), times), 0);
    photos::begin();
    thumb = loadThumb(kBuiltIns);
    CHECK(thumb && thumb->bits[0] == 0xFF);
    checkScene(thumb, 100, 75);
    {
        std::ifstream file(cacheFile, std::ios::binary);
        file.seekg(12);
        CHECK_EQ(file.get(), 0xFF);
    }

    // Miss: a damaged cache file is ignored.
    stdfs::resize_file(cacheFile, 100);
    photos::begin();
    checkScene(loadThumb(kBuiltIns), 100, 75);
    CHECK_EQ(stdfs::file_size(cacheFile), 12u + 975u);
}

TEST(photos_full_cache_keeps_the_three_most_recent) {
    Card card;
    for (const char* name : {"a.jpg", "b.jpg", "c.jpg", "d.jpg"}) card.add("baseline.jpg", name);
    photos::begin();
    for (int i = 0; i < 4; ++i) CHECK(loadFull(kBuiltIns + i) != nullptr);
    // b, c, d are cached; a was evicted and loads again.
    CHECK(photos::full(kBuiltIns + 3) != nullptr);
    CHECK(photos::full(kBuiltIns + 2) != nullptr);
    CHECK(photos::full(kBuiltIns + 1) != nullptr);
    CHECK(loadFull(kBuiltIns + 0) != nullptr);
    // Now d is the least recently used.
    CHECK(photos::full(kBuiltIns + 2) != nullptr);
    CHECK(photos::full(kBuiltIns + 1) != nullptr);
    CHECK(photos::full(kBuiltIns + 3) == nullptr);
    // A picture handed out stays valid after eviction.
    const photos::PicturePtr held = photos::full(kBuiltIns + 3);
    for (int i = 0; i < kBuiltIns; ++i) photos::full(i);
    checkScene(held, 400, 300);
}

TEST(photos_thumbnail_cache_holds_sixty) {
    Card card;
    for (int i = 0; i < photos::kThumbCacheSize + 1; ++i) card.add("grey.png", "t" + std::to_string(i) + ".png");
    photos::begin();
    for (int i = 0; i < photos::kThumbCacheSize + 1; ++i) CHECK(loadThumb(kBuiltIns + i) != nullptr);
    CHECK(photos::thumbnail(kBuiltIns + 1) != nullptr);
    const uint32_t before = photos::version();
    CHECK(photos::thumbnail(kBuiltIns) == nullptr);  // evicted; comes back from the card cache
    CHECK(photos::version() != before);
    CHECK(photos::thumbnail(kBuiltIns) != nullptr);
}

TEST(photos_one_worker_job_serves_every_request) {
    Card card;
    const int pictures = 40;  // more than the worker's queue holds on the board
    for (int i = 0; i < pictures; ++i) card.add("grey.png", "t" + std::to_string(i) + ".png");
    photos::begin();
    host::holdWorkers(true);
    for (int i = 0; i < pictures; ++i) CHECK(photos::thumbnail(kBuiltIns + i) == nullptr);
    CHECK_EQ(host::heldWorkers(), size_t{1});
    // The job posts its successor: one at a time, until the requests are served.
    int jobs = 0;
    while (host::heldWorkers() > 0) {
        CHECK_EQ(host::heldWorkers(), size_t{1});
        host::runHeldWorker();
        sys::runPending();  // the successor is posted through the UI thread
        ++jobs;
    }
    CHECK_EQ(jobs, 24);  // the oldest requests were dropped: scrolled past
    CHECK(photos::thumbnail(kBuiltIns + pictures - 1) != nullptr);
    // An idle service starts a job for the next request.
    CHECK(photos::thumbnail(kBuiltIns) == nullptr);
    CHECK_EQ(host::heldWorkers(), size_t{1});
    host::runHeldWorker();
    sys::runPending();
    CHECK(photos::thumbnail(kBuiltIns) != nullptr);
    CHECK_EQ(host::heldWorkers(), size_t{0});
    host::holdWorkers(false);
}

TEST(photos_card_removed_and_standby_choice) {
    Card card;
    card.add("baseline.jpg", "a.jpg");
    card.add("rgb.png", "b.png");
    photos::begin();
    CHECK_EQ(photos::count(), kBuiltIns + 2);
    CHECK_EQ(photos::standbyIndex(), 0);
    svc::settings::setString(svc::settings::key::kStandbyPhoto, "builtin:kanbara");
    CHECK_EQ(photos::standbyIndex(), photos::indexOf("builtin:kanbara"));
    CHECK(photos::standbyIndex() > 0);
    svc::settings::setString(svc::settings::key::kStandbyPhoto, "sd:b.png");
    CHECK_EQ(photos::standbyIndex(), kBuiltIns + 1);
    CHECK(loadFull(kBuiltIns + 1) != nullptr);

    // Pulled without a rescan: the next load notices and the card pictures go away.
    host::setSdPresent(false);
    CHECK(photos::full(kBuiltIns) == nullptr);
    CHECK_EQ(photos::count(), kBuiltIns);
    CHECK_EQ(photos::standbyIndex(), 0);
    CHECK(photos::full(0) != nullptr);

    // Back in, with one file replaced by a different picture of the same name.
    host::setSdPresent(true);
    card.add("12mp.jpg", "b.png");
    photos::rescan();
    CHECK_EQ(photos::count(), kBuiltIns + 2);
    CHECK_EQ(photos::standbyIndex(), kBuiltIns + 1);
    svc::settings::setString(svc::settings::key::kStandbyPhoto, "");
}
