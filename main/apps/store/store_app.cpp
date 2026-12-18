#include "apps/store/store_app.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "apps/store/app_header.h"
#include "apps/store/store_icons.h"
#include "core/app_manifest.h"
#include "core/l10n.h"
#include "gfx/typography.h"
#include "svc/store.h"
#include "svc/update.h"
#include "sys/app.h"
#include "sys/ui_loop.h"
#include "ui/controls/alert.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/list_screen.h"
#include "ui/controls/progress.h"
#include "ui/controls/search_field.h"
#include "ui/controls/segmented_control.h"
#include "ui/controls/text_entry.h"
#include "ui/metrics.h"
#include "ui/nav_stack.h"
#include "ui/scroll_view.h"

namespace app::store {

namespace {

namespace st = svc::store;

std::string sizeText(uint32_t bytes) { return std::to_string((bytes + 1023) / 1024) + " KB"; }

const char* failureText(st::Failure failure) {
    switch (failure) {
        case st::Failure::None: return "";
        case st::Failure::Network: return L("无法连接到商店。", "The store cannot be reached.");
        case st::Failure::BadSignature:
        case st::Failure::BadCatalog:
        case st::Failure::OldCatalog: return L("商店的目录未通过校验。", "The store's catalog did not pass the check.");
        case st::Failure::NotListed: return L("商店里没有这个应用。", "The store does not list this app.");
        case st::Failure::Revoked: return L("这个版本已被撤回。", "This version was withdrawn.");
        case st::Failure::NeedsUpdate: return L("需要更新系统软件。", "Needs a newer system version.");
        case st::Failure::Corrupt: return L("下载的文件已损坏。", "The download was damaged.");
        case st::Failure::NoSpace: return L("存储空间不足。", "Not enough storage.");
        case st::Failure::Storage: return L("无法写入存储。", "Storage cannot be written.");
        case st::Failure::Cancelled: return L("已取消。", "Cancelled.");
    }
    return "";
}

const st::Installed* installedOf(const st::Snapshot& s, const std::string& id) {
    for (const st::Installed& app : s.installed) {
        if (app.id == id) return &app;
    }
    return nullptr;
}

ui::Row action(std::string title, std::function<void()> run) {
    return {.title = std::move(title), .destructive = true, .onTap = std::move(run)};
}

std::string nameOf(const st::Listing& listing) { return L(listing.nameZh.c_str(), listing.nameEn.c_str()); }

// The catalog's name, else the app table's (an app no longer listed), else the id.
std::string titleOf(const st::Snapshot& s, const std::string& id) {
    if (const st::Listing* listing = s.catalog.find(id)) return nameOf(*listing);
    if (const sys::AppInfo* app = sys::findApp(id.c_str())) return app->name();
    return id;
}

// The failure of the last operation, for the page of the app it was for (the
// root's for a refresh), and only once it has ended.
const char* failureFor(const st::Snapshot& s, const std::string& id) {
    return s.phase == st::Phase::Idle && s.lastId == id ? failureText(s.failure) : "";
}

// A refresh in progress, which Cancel stops: with no network it can take
// kGiveUpMs before it fails.
void checkingRows(ui::ListBuilder& b, const st::Snapshot& s) {
    b.row({.title = s.cancelling ? L("正在取消…", "Cancelling…") : L("正在检查…", "Checking…"),
           .accessory = ui::Accessory::spinner()});
    if (!s.cancelling) b.row(action(L("取消", "Cancel"), [] { st::cancel(); }));
}

// The names of st::kCategories, in its order: a segment each.
const char* categoryName(size_t category) {
    static constexpr std::array<std::pair<const char*, const char*>, 4> kNames = {
        {{"工具", "Tools"}, {"办公", "Work"}, {"游戏", "Games"}, {"生活", "Life"}}};
    static_assert(kNames.size() == st::kCategories.size(), "a name for each of svc::store::kCategories");
    return L(kNames[category].first, kNames[category].second);
}

// Whether `name` holds `query`, letters in either case.
bool holds(std::string_view name, std::string_view query) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    return std::search(name.begin(), name.end(), query.begin(), query.end(),
                       [&](char a, char b) { return lower(a) == lower(b); }) != name.end();
}

// Whether an app named `zh` and `en` is found by `query` (all are when it is
// empty): by either name, whatever the language shown.
bool found(std::string_view zh, std::string_view en, std::string_view query) {
    return query.empty() || holds(zh, query) || holds(en, query);
}

// The top of the Store's list: the search field, and under it the segments
// of the categories the catalog uses (none when it uses none).
class Filter : public ui::View {
public:
    ui::SearchField search;
    std::function<void(int category)> onCategory;  // in st::kCategories; -1 for All

    Filter() {
        search.placeholder = L("应用名称", "App Name");
        add(&search);
    }

    // The categories to offer, in st::kCategories; the shown one stays
    // selected while it is among them.
    void offer(std::vector<int> categories, int shown) {
        if (categories == categories_ && (segments_ != nullptr) == !categories.empty()) return;
        categories_ = std::move(categories);
        if (segments_ != nullptr) remove(segments_.get());
        segments_.reset();
        // The new segments need a frame even when the header keeps its height.
        setNeedsLayout();
        if (categories_.empty()) return;
        std::vector<std::string> names{L("全部", "All")};
        for (int category : categories_) names.push_back(categoryName(static_cast<size_t>(category)));
        segments_ = std::make_unique<ui::SegmentedControl>(std::move(names));
        auto at = std::find(categories_.begin(), categories_.end(), shown);
        segments_->select(at == categories_.end() ? 0 : static_cast<int>(at - categories_.begin()) + 1);
        segments_->onChange = [this](int index) {
            if (onCategory) onCategory(index == 0 ? -1 : categories_[static_cast<size_t>(index - 1)]);
        };
        add(segments_.get());
    }
    ui::SegmentedControl* segments() const { return segments_.get(); }

    int heightFor(int) const {
        int h = kTop + ui::metrics::kTextFieldHeight;
        if (segments_ != nullptr) h += kGap + ui::metrics::kSegmentedHeight;
        return h + ui::metrics::kListTopPadding;
    }

    void layout() override {
        int w = frame.w - 2 * ui::metrics::kScreenMargin;
        search.frame = {ui::metrics::kScreenMargin, kTop, w, ui::metrics::kTextFieldHeight};
        if (segments_ != nullptr) {
            segments_->frame = {ui::metrics::kScreenMargin, search.frame.bottom() + kGap, w, ui::metrics::kSegmentedHeight};
        }
    }

private:
    static constexpr int kTop = 4;
    static constexpr int kGap = 8;
    std::vector<int> categories_;
    std::unique_ptr<ui::SegmentedControl> segments_;
};

// A list that follows the store: rebuilt whenever its state moves.
class StoreScreen : public ui::ListScreen {
public:
    using ui::ListScreen::ListScreen;
    void onAppear() override {
        seen_ = st::version();
        ui::ListScreen::onAppear();
    }
    void tick(uint32_t nowMs) override {
        ui::ListScreen::tick(nowMs);
        if (st::version() == seen_) return;
        seen_ = st::version();
        reload();
    }

private:
    uint32_t seen_ = 0;
};

// Whether a Store page may fetch an icon or an app's details now: not while
// an operation of the store runs (`idle` false), nor while Software Update
// downloads: transfers run one after the other (sys::transfer), so a fetch would
// come only when that ends, minutes later, for a page long closed.
bool canFetch(bool idle) {
    static uint32_t seen = 0;
    static bool downloading = false;
    if (uint32_t version = svc::update::version(); version != seen) {
        seen = version;
        downloading = svc::update::snapshot().state == svc::update::State::Downloading;
    }
    return idle && !downloading;
}

// What the main action does for the app: a download's ring or a spinner while
// it is busy, else Get or Update when the catalog has a version it can install,
// else Open once installed. Get and Update are disabled while another
// operation runs, Open until the app table has the app. `filled` draws Get and
// Update filled (the page's main action) rather than outlined (a row's).
ui::Accessory actionFor(const st::Snapshot& s, const std::string& id, const st::Listing* listing, bool filled) {
    bool idle = s.phase == st::Phase::Idle;
    if (!idle && s.busyId == id) {
        if (s.phase == st::Phase::Downloading && !s.cancelling) return ui::Accessory::progress(s.progress, [] { st::cancel(); });
        return ui::Accessory::spinner();
    }
    const st::Installed* have = installedOf(s, id);
    bool installable = listing != nullptr && listing->api <= core::kAppApiLevel;
    if (installable && (have == nullptr || have->version != listing->version)) {
        std::function<void()> get;
        if (idle) get = [id] { st::install(id); };
        return ui::Accessory::button(have == nullptr ? L("获取", "Get") : L("更新", "Update"), filled, std::move(get));
    }
    if (have == nullptr) return {};
    std::function<void()> open;
    if (sys::findApp(id.c_str()) != nullptr) open = [id] { sys::openApp(id.c_str()); };
    return ui::Accessory::button(L("打开", "Open"), true, std::move(open));
}

std::string needsUpdate() { return L("需要更新系统软件", "Needs a newer system version"); }

namespace m = ui::metrics;

// One screenshot of a preview, filling the screen; a spinner until it comes.
class ShotPage : public ui::View {
public:
    std::function<void()> onTap;

    ShotPage() { add(&spinner_); }
    void set(std::shared_ptr<const st::Screenshot> shot, bool failed) {
        shot_ = std::move(shot);
        failed_ = failed;
        spinner_.hidden = shot_ != nullptr || failed_;
        invalidate();
    }
    void layout() override {
        spinner_.frame = {(frame.w - spinner_.frame.w) / 2, (frame.h - spinner_.frame.h) / 2, spinner_.frame.w,
                          spinner_.frame.h};
    }
    void draw(gfx::Canvas& c) override {
        // As Photos shows a picture: as it was taken, in dark mode too.
        if (shot_) {
            c.drawBitmapOpaque({reinterpret_cast<const uint8_t*>(shot_->file.data()) + shot_->bits,
                                st::kScreenshotWidth, st::kScreenshotHeight},
                               0, 0, sys::darkMode());
        } else if (failed_) {
            ui::draw::text(c, {m::kScreenMargin, frame.h / 2 - 10, frame.w - 2 * m::kScreenMargin, 20},
                           L("无法载入这张截图。", "This screenshot cannot be loaded."), gfx::type::body,
                           gfx::Align::Center);
        }
    }
    bool wantsTouch() const override { return true; }
    // A drag is the pager's, which cancels the touch here: what ends here is a tap.
    void touch(const ui::TouchEvent& e) override {
        if (e.phase == ui::TouchEvent::Phase::Up && onTap) onTap();
    }

private:
    std::shared_ptr<const st::Screenshot> shot_;
    bool failed_ = false;
    ui::Spinner spinner_;
};

// A paper capsule with an ink edge under the page dots, so they read over
// any screenshot.
class DotsPlate : public ui::View {
public:
    void draw(gfx::Canvas& c) override {
        c.fillRoundRect(bounds(), frame.h / 2, gfx::kPaper);
        c.strokeRoundRect(bounds(), frame.h / 2);
    }
};

constexpr int kPlateBottom = 12;  // from the dots' plate to the screen's bottom edge

// Held by a fetch of an app page's details or a preview's screenshot on its
// way. It goes on after its screen closes, so this outlives the screens:
// opening one again and again queues no more than one job behind a stalled
// transfer, besides the icons' one (StoreIcons). The fetch's closures own the
// token, so it also ends when they are dropped unrun, as host::reset() drops
// them between tests.
std::weak_ptr<void> gPageFetch;

class PreviewScreen;
PreviewScreen* gPreview = nullptr;  // the one on screen, for route() and the screenshots that come

// An app's screenshots, a page each and full screen, as Photos shows a
// picture: the bars and Back come over the top with a tap, and dots under
// them say which page shows. The screenshots are fetched while it shows, one
// at a time, the page showing first, and freed when it closes.
class PreviewScreen : public ui::Screen {
public:
    PreviewScreen(st::Listing listing, std::shared_ptr<const st::Details> details)
        : listing_(std::move(listing)), details_(std::move(details)) {
        gPreview = this;
        navBarHidden = true;
        title = L("预览", "Preview");
        count_ = static_cast<int>(details_->screenshotCount());
        pager_.paging = true;
        pager_.showsIndicator = false;
        pager_.onPageChanged = [this](int page) { dots_.setCurrent(page); };
        for (int i = 0; i < count_; ++i) {
            pages_[i].onTap = [this] { setChrome(!chrome_); };
            pager_.content().add(&pages_[i]);
        }
        dots_.setCount(count_);
        plate_.hidden = dots_.hidden = count_ < 2;
        add(&pager_);
        add(&plate_);
        add(&dots_);
    }
    ~PreviewScreen() override {
        if (gPreview == this) gPreview = nullptr;
    }
    const std::string& id() const { return listing_.id; }

    // The whole screen, under the bars as a picture in Photos is.
    void layout() override {
        pager_.frame = bounds();
        for (int i = 0; i < count_; ++i) pages_[i].frame = {i * frame.w, 0, frame.w, frame.h};
        pager_.setContentLength(count_ * frame.w);
        int plateW = (count_ - 1) * m::kPageDotPitch + m::kPageDot + 16, plateH = m::kPageDot + 10;
        plate_.frame = {(frame.w - plateW) / 2, frame.h - kPlateBottom - plateH, plateW, plateH};
        dots_.frame = plate_.frame;
    }

    void onAppear() override {
        showing_ = true;
        applyChrome();
    }
    // Only the fetching stops: the stack calls this before Back slides the
    // preview away, and a back swipe given up shows it again. The
    // screenshots go with the screen.
    void onDisappear() override {
        showing_ = false;
        sys::setChromeHidden(false);
        fetching_ = -1;
    }

    void tick(uint32_t) override {
        if (!showing_ || !gPageFetch.expired()) return;
        if (st::version() != storeSeen_) {
            storeSeen_ = st::version();
            idle_ = st::snapshot().phase == st::Phase::Idle;
        }
        if (!canFetch(idle_)) return;
        // The page showing, then those after it, then those before.
        for (int k = 0; k < count_; ++k) {
            int i = (pager_.page() + k) % count_;
            if (shots_[i] || failed_[i]) continue;
            fetch(static_cast<size_t>(i));
            return;
        }
    }

    // A fetch may be one an earlier preview of the app asked for: it is taken
    // if this one has not got that screenshot yet, unless it failed, and then
    // this one asks for its own, as an app page does its details.
    void arrived(size_t i, const std::array<uint8_t, 32>& sha256, std::shared_ptr<const st::Screenshot> shot) {
        bool own = static_cast<int>(i) == fetching_;
        if (own) fetching_ = -1;
        if (!showing_ || i >= static_cast<size_t>(count_) || shots_[i] || failed_[i] ||
            details_->screenshot(i).sha256 != sha256 || (shot == nullptr && !own)) {
            return;
        }
        failed_[i] = shot == nullptr;
        shots_[i] = std::move(shot);
        pages_[i].set(shots_[i], failed_[i]);
    }

    void drawOverlay(gfx::Canvas& c) override {
        if (!chrome_) return;
        // Ink rules, not tone hairlines, as over a picture in Photos.
        int band = m::kStatusBarHeight + m::kNavBarHeight;
        c.fillRect({0, 0, frame.w, band}, gfx::kPaper);
        c.hline(0, band, frame.w);
    }

private:
    st::Listing listing_;
    std::shared_ptr<const st::Details> details_;  // the refs of the screenshots
    int count_ = 0;
    ui::ScrollView pager_{ui::ScrollView::Axis::Horizontal};
    std::array<ShotPage, st::kMaxScreenshots> pages_;
    DotsPlate plate_;
    ui::PageDots dots_;
    std::array<std::shared_ptr<const st::Screenshot>, st::kMaxScreenshots> shots_;
    std::array<bool, st::kMaxScreenshots> failed_{};
    int fetching_ = -1;  // the screenshot this preview asked for, while it is on its way
    bool showing_ = false;
    bool chrome_ = false;
    bool idle_ = false;  // the store, as of storeSeen_
    uint32_t storeSeen_ = 0;

    void fetch(size_t i) {
        auto token = std::make_shared<char>();
        fetching_ = static_cast<int>(i);
        gPageFetch = token;
        const st::FileRef& file = details_->screenshot(i);
        st::fetchScreenshot(listing_, i, file,
                            [id = listing_.id, i, sha256 = file.sha256, token = std::move(token)](
                                std::shared_ptr<const st::Screenshot> shot) mutable {
                                token.reset();  // before arrived(), as for the details
                                if (gPreview != nullptr && gPreview->id() == id) gPreview->arrived(i, sha256, std::move(shot));
                            });
    }

    void setChrome(bool shown) {
        chrome_ = shown;
        applyChrome();
    }
    void applyChrome() {
        navBarHidden = !chrome_;
        sys::setChromeHidden(!chrome_);
        invalidate();
    }
};

class AppPage;
AppPage* gAppPage = nullptr;  // the one on screen, for route() and the details that come

// One app, as the App Store shows one: the header (AppHeader) with what the
// app is and its main action, then the installed version when it differs,
// and Remove App, which asks first. Its details are fetched when the page
// opens and freed when it closes.
class AppPage : public StoreScreen {
public:
    // `preview`: opens the preview over the page once its details come, if they
    // have screenshots (the route to the preview).
    AppPage(std::string id, bool preview) : StoreScreen({}, false), id_(std::move(id)), previewWanted_(preview) {
        gAppPage = this;
        list().setHeader(&header_, [this](int width) { return header_.heightFor(width); });
    }
    ~AppPage() override {
        if (gAppPage == this) gAppPage = nullptr;
    }
    const std::string& id() const { return id_; }

    // The dispatcher asks this once, where a touch starts. The details may take
    // minutes on a stalled link: a preview that came after the user had gone on
    // with the page would open over what they are doing.
    ui::View* hitTest(core::Point local) override {
        previewWanted_ = false;
        return StoreScreen::hitTest(local);
    }

    void tick(uint32_t nowMs) override {
        StoreScreen::tick(nowMs);
        // Open waits for the app table, which is read again after the store's
        // change; an installed app's glyph is the table's, freed when it is.
        if (openable() != openable_ || sys::appsVersion() != appsSeen_ || icons().version() != iconsSeen_) reload();
        if (previewWanted_) openPreview();
        if (!listing_ || !canFetch(idle_)) return;
        icons().want(*listing_);
        if (details_.state == Details::State::Wanted && gPageFetch.expired()) {
            details_.state = Details::State::Fetching;
            auto token = std::make_shared<char>();
            gPageFetch = token;
            st::fetchDetails(*listing_, [id = id_, sha256 = details_.sha256, token = std::move(token)](
                                            std::shared_ptr<const st::Details> details) mutable {
                token.reset();  // before arrived(), so a page it leaves Wanted can ask
                if (gAppPage != nullptr && gAppPage->id() == id) gAppPage->arrived(sha256, std::move(details));
            });
        }
    }

    void build(ui::ListBuilder& b) override {
        st::Snapshot s = st::snapshot();
        openable_ = openable();  // before any return, or tick() reloads every frame
        appsSeen_ = sys::appsVersion();
        iconsSeen_ = icons().version();
        idle_ = s.phase == st::Phase::Idle;
        const st::Listing* listing = s.catalog.find(id_);
        const st::Installed* have = installedOf(s, id_);
        listing_.reset();
        if (listing != nullptr) listing_ = *listing;
        // An app the catalog does not list has no screenshots to wait for.
        if (listing == nullptr && s.haveCatalog) previewWanted_ = false;
        follow(listing);

        AppHeader::Content top;
        if (listing != nullptr) top.icon = icons().find(*listing);
        const sys::AppInfo* app = sys::findApp(id_.c_str());
        if (top.icon == nullptr && have != nullptr && app != nullptr) top.icon = app->glyph;
        top.name = titleOf(s, id_);
        top.action = actionFor(s, id_, listing, true);
        top.note = failureFor(s, id_);
        if (top.note.empty() && listing != nullptr && listing->api > core::kAppApiLevel) top.note = needsUpdate();
        if (listing != nullptr || have != nullptr) {
            top.facts = {{{L("版本", "Version"), listing != nullptr ? listing->version : have->version},
                          {L("大小", "Size"), listing != nullptr ? sizeText(listing->bytes()) : "—"},
                          {L("开发者", "Developer"), id_.substr(0, id_.find('.'))}}};
        }
        if (listing != nullptr) {
            top.subtitle = L(listing->subtitleZh.c_str(), listing->subtitleEn.c_str());
            top.whatsNewVersion = L("版本 ", "Version ") + listing->version;
            bool chinese = core::language() == core::Language::Chinese;
            switch (details_.state) {
                case Details::State::None: break;
                case Details::State::Wanted:
                case Details::State::Fetching: top.status = L("正在载入…", "Loading…"); break;
                case Details::State::Failed: top.status = L("无法载入简介。", "The description cannot be loaded."); break;
                case Details::State::Ready:
                    top.whatsNew = details_.data->whatsNew(chinese);
                    top.description = details_.data->description(chinese);
                    break;
            }
        }
        header_.set(std::move(top));

        if (listing != nullptr && details_.state == Details::State::Ready && details_.data->screenshotCount() > 0) {
            b.section();
            b.row({.title = L("预览", "Preview"),
                   .accessory = ui::Accessory::chevron(),
                   .onTap = [this, listing = *listing, details = details_.data] {
                       nav()->push(std::make_unique<PreviewScreen>(listing, details));
                   }});
        }
        if (have != nullptr && listing != nullptr && have->version != listing->version) {
            b.section();
            b.row({.title = L("已安装的版本", "Installed version"), .value = have->version});
        }
        if (s.phase == st::Phase::Checking) {
            b.section();
            checkingRows(b, s);
        } else if (have != nullptr && idle_) {
            b.section();
            b.row(action(L("删除应用", "Remove App"), [this] { confirmRemove(); }));
        }
    }

private:
    // The listing's details.json, while the page is open.
    struct Details {
        enum class State : uint8_t { None, Wanted, Fetching, Ready, Failed };
        State state = State::None;
        std::array<uint8_t, 32> sha256{};  // of the file wanted
        std::shared_ptr<const st::Details> data;
    };

    std::string id_;
    bool previewWanted_;
    AppHeader header_;
    std::optional<st::Listing> listing_;  // as the page shows it
    Details details_;
    bool openable_ = false;
    bool idle_ = false;  // the store, as of the last build
    uint32_t appsSeen_ = 0;
    uint32_t iconsSeen_ = 0;

    bool openable() const { return sys::findApp(id_.c_str()) != nullptr; }

    // Once the listing's details are in, or known not to come: the preview over
    // the page when they have screenshots, else the page stays.
    void openPreview() {
        bool waiting = details_.state == Details::State::Wanted || details_.state == Details::State::Fetching;
        if (!listing_ || waiting || nav() == nullptr || nav()->top() != this || nav()->transitioning()) return;
        previewWanted_ = false;
        if (details_.state == Details::State::Ready && details_.data->screenshotCount() > 0) {
            nav()->push(std::make_unique<PreviewScreen>(*listing_, details_.data), false);
        }
    }

    // Wants the details of the catalog's listing, again when the catalog has
    // other details for it, and drops them when it has none.
    void follow(const st::Listing* listing) {
        if (listing == nullptr || listing->details.size == 0) {
            details_ = {};
        } else if (details_.state == Details::State::None || details_.sha256 != listing->details.sha256) {
            details_ = {.state = Details::State::Wanted, .sha256 = listing->details.sha256, .data = nullptr};
        }
    }

    // The fetch may be one a page opened before this one asked for: a page
    // still Wanted takes what it brought, unless it failed, and then asks
    // for its own.
    void arrived(const std::array<uint8_t, 32>& sha256, std::shared_ptr<const st::Details> details) {
        bool takes = details_.state == Details::State::Fetching ||
                     (details_.state == Details::State::Wanted && details != nullptr);
        if (!takes || details_.sha256 != sha256) return;
        details_.state = details != nullptr ? Details::State::Ready : Details::State::Failed;
        details_.data = std::move(details);
        reload();
    }

    void confirmRemove() {
        ui::Alert::show(L("删除这个应用？", "Remove this app?"),
                        L("应用和它保存的数据都会被删除。", "The app and the data it saved are deleted."),
                        {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                         {.label = L("删除", "Remove"),
                          .role = ui::AlertButton::Role::Destructive,
                          .action = [id = id_] { st::remove(id); }}});
    }
};

// The catalog: every app it lists, then those installed that it no longer does.
// A row shows the app's icon, its subtitle and acts from its capsule (Get,
// Update, Open, or the download's ring: actionFor); the rest of the row opens
// the app's page.
class RootPage : public StoreScreen {
public:
    RootPage() : StoreScreen(L("商店", "Store"), true) {
        filter_.search.onTap = [this] { edit(); };
        filter_.onCategory = [this](int category) {
            category_ = category;
            reload();
        };
        list().setHeader(&filter_, [this](int width) { return filter_.heightFor(width); });
    }
    ~RootPage() override { *alive_ = false; }

    void onAppear() override {
        st::refreshIfOld();
        icons().retry();
        StoreScreen::onAppear();
    }

    void tick(uint32_t nowMs) override {
        StoreScreen::tick(nowMs);
        // A local glyph is the app table's, freed when the table is rebuilt.
        if (sys::appsVersion() != appsSeen_ || icons().version() != iconsSeen_) reload();
        // The catalog's icons.bin first; then only the rows on screen fetch
        // their icons that it did not give, and only when canFetch().
        if (!canFetch(idle_)) return;
        icons().wantAll(catalog_);
        int top = scroll().toScreen({0, 0}).y, bottom = top + scroll().frame.h;
        for (const auto& [row, listing] : listed_) {
            if (row >= list().rowCount()) continue;
            core::Rect frame = list().rowFrame(row);
            int y = list().toScreen({0, frame.y}).y;
            if (y < bottom && y + frame.h > top) icons().want(catalog_.apps[listing]);
        }
    }

    void build(ui::ListBuilder& b) override {
        st::Snapshot s = st::snapshot();
        appsSeen_ = sys::appsVersion();
        iconsSeen_ = icons().version();
        listed_.clear();
        bool checking = s.phase == st::Phase::Checking;
        idle_ = s.phase == st::Phase::Idle;
        if (!s.haveCatalog) {
            catalog_ = {};
            category_ = -1;
            filter_.offer({}, -1);
            // Installed apps can still be opened and removed without one.
            b.section({}, failureFor(s, {}));
            if (checking) {
                checkingRows(b, s);
            } else {
                b.row(action(L("重试", "Try Again"), [] { st::refresh(); }));
            }
            bool header = false;
            for (const st::Installed& app : s.installed) {
                std::string name = titleOf(s, app.id);
                if (!found(name, name, query_)) continue;
                if (!header) b.section(L("已安装", "Installed"));
                header = true;
                b.row(unlisted(s, app));
            }
            return;
        }
        // This build's rows point at no other icons; the rows before it are
        // replaced before the next draw.
        if (s.catalog.serial != catalog_.serial || catalog_.apps.empty()) icons().keepOnly(s.catalog);
        std::vector<int> used;
        for (const st::Listing& listing : s.catalog.apps) {
            if (listing.category >= 0 && std::find(used.begin(), used.end(), listing.category) == used.end()) {
                used.push_back(listing.category);
            }
        }
        std::sort(used.begin(), used.end());
        if (std::find(used.begin(), used.end(), category_) == used.end()) category_ = -1;
        filter_.offer(std::move(used), category_);
        b.section(L("应用", "Apps"));
        size_t row = 0;
        for (size_t i = 0; i < s.catalog.apps.size(); ++i) {
            const st::Listing& listing = s.catalog.apps[i];
            if (category_ >= 0 && listing.category != category_) continue;
            if (!found(listing.nameZh, listing.nameEn, query_)) continue;
            listed_.emplace_back(row++, i);
            std::string detail = listing.api > core::kAppApiLevel ? needsUpdate()
                                 : !listing.subtitleEn.empty()     ? L(listing.subtitleZh.c_str(), listing.subtitleEn.c_str())
                                                                   : listing.version + " · " + sizeText(listing.bytes());
            b.row(appRow(listing.id, nameOf(listing), std::move(detail), icons().find(listing),
                         actionFor(s, listing.id, &listing, false)));
        }
        if (row == 0) b.row({.title = L("没有找到应用", "No Apps Found")});
        bool header = false;
        // They have no category: under All alone, found by the name shown.
        for (const st::Installed& app : s.installed) {
            if (s.catalog.find(app.id) != nullptr || category_ >= 0) continue;
            std::string name = titleOf(s, app.id);
            if (!found(name, name, query_)) continue;
            if (!header) b.section(L("不在商店中", "No Longer in the Store"));
            header = true;
            b.row(unlisted(s, app));
        }
        b.section({}, failureFor(s, {}));
        if (checking) {
            checkingRows(b, s);
        } else {
            b.row(action(L("再次检查", "Check Again"), [] {
                icons().retry();
                st::refresh();
            }));
        }
        catalog_ = std::move(s.catalog);
    }

private:
    Filter filter_;
    // The text entry answers later, perhaps after this screen has gone.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::string query_;  // what the search field holds
    int category_ = -1;  // the segment shown, in st::kCategories; -1 for All
    st::Catalog catalog_;                             // as the rows show it
    std::vector<std::pair<size_t, size_t>> listed_;  // row, its listing in catalog_
    uint32_t appsSeen_ = 0;
    uint32_t iconsSeen_ = 0;
    bool idle_ = false;  // the store, as of the last build

    ui::Row appRow(const std::string& id, std::string title, std::string detail, const gfx::Bitmap* icon,
                   ui::Accessory accessory) {
        return {.icon = icon,
                .appIcon = true,
                .title = std::move(title),
                .subtitle = std::move(detail),
                .accessory = std::move(accessory),
                .onTap = [this, id] { nav()->push(std::make_unique<AppPage>(id, false)); }};
    }

    void edit() {
        ui::TextEntryOptions options;
        options.title = L("搜索应用", "Search Apps");
        options.placeholder = filter_.search.placeholder;
        options.text = query_;
        options.returnLabel = L("搜索", "Search");
        options.maxLength = core::kMaxAppNameBytes;
        // Return with the field emptied shows every app again.
        ui::presentTextEntry(std::move(options), [this, alive = alive_](const std::string& text) {
            if (!*alive) return;
            query_ = filter_.search.text = text;
            filter_.search.invalidate();
            reload();
            scroll().scrollTo(0);
        });
    }

    // An installed app the catalog does not list (or no catalog yet), with
    // the glyph of its package.
    ui::Row unlisted(const st::Snapshot& s, const st::Installed& app) {
        const sys::AppInfo* info = sys::findApp(app.id.c_str());
        return appRow(app.id, titleOf(s, app.id), app.version, info != nullptr ? info->glyph : nullptr,
                      actionFor(s, app.id, nullptr, false));
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() { return std::make_unique<RootPage>(); }

void openRoute(ui::NavStack& nav, const char* route) {
    std::string_view r = route;
    if (!r.starts_with(st::kAppPageRoute)) return;
    r.remove_prefix(std::size(st::kAppPageRoute) - 1);
    bool preview = r.ends_with(st::kPreviewRoute);
    if (preview) r.remove_suffix(std::size(st::kPreviewRoute) - 1);
    if (r.empty()) return;
    nav.popToRoot(false);
    nav.push(std::make_unique<AppPage>(std::string(r), preview), false);
}

std::string route(const ui::NavStack& nav) {
    if (gAppPage == nullptr || nav.top() == nullptr) return "";
    if (nav.top() == gAppPage) return st::kAppPageRoute + gAppPage->id();
    if (nav.top() == gPreview) return st::kAppPageRoute + gAppPage->id() + st::kPreviewRoute;
    return "";
}

}  // namespace app::store
