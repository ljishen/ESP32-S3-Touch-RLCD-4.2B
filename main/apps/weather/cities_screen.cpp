// Where the weather is for: the device's own location, the city chosen before, or
// one found by name.
#include <cstdlib>
#include <memory>
#include <vector>

#include "apps/weather/weather.h"
#include "apps/weather/weather_model.h"
#include "core/l10n.h"
#include "core/utf8.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/settings.h"
#include "sys/console.h"
#include "ui/controls/control.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/list_view.h"
#include "ui/controls/text_entry.h"
#include "ui/nav_stack.h"
#include "ui/scroll_view.h"

namespace app::weather {

namespace {

namespace m = ui::metrics;
namespace type = gfx::type;
namespace key = svc::settings::key;

// Looks like a text field; tapping it raises the keyboard over the whole screen,
// which has no room for results beside it.
class SearchField : public ui::Control {
public:
    std::string text;

    void draw(gfx::Canvas& c) override {
        core::Rect r = bounds();
        c.strokeRoundRect(r, m::kTextFieldRadius);
        const gfx::Bitmap& glyph = gfx::icon::search_16;
        c.drawBitmap(glyph, m::kTextFieldInset, (r.h - glyph.height) / 2);
        core::Rect area{m::kTextFieldInset + glyph.width + 8, 0, r.w - 2 * m::kTextFieldInset - glyph.width - 8, r.h};
        if (text.empty()) {
            // As in TextField: the placeholder is a size smaller rather than grey.
            ui::draw::text(c, area, wx::searchHint(), type::footnote);
        } else {
            ui::draw::text(c, area, text, type::body);
        }
        if (pressed()) c.fillRoundRect(r.inset(1), m::innerRadius(m::kTextFieldRadius, 1), gfx::Paint::invert());
    }
};

// Whether the face can draw all of `text`. The faces carry GB 2312; a province in
// traditional characters would come out as boxes.
bool drawable(const std::string& text, const gfx::Font& font) {
    for (size_t i = 0; i < text.size();) {
        if (font.glyph(core::utf8::decodeNext(text, i)) == nullptr) return false;
    }
    return true;
}

class CitiesScreen;
CitiesScreen* gCities = nullptr;  // for the console's `state`

class CitiesScreen : public ui::Screen {
public:
    CitiesScreen() {
        title = L("地点", "Places");
        add(&field_);
        add(&scroll_);
        list_.attach(scroll_);
        list_.builder = [this](ui::ListBuilder& b) { build(b); };
        field_.onTap = [this] { edit(); };
        gCities = this;
    }
    ~CitiesScreen() override {
        *alive_ = false;
        if (gCities == this) gCities = nullptr;
    }

    void describe(sys::console::Fields& f) const {
        static constexpr const char* kNames[] = {"idle", "searching", "results", "empty", "failed"};
        f.text("wx_search", kNames[static_cast<int>(search_)]);
        f.text("wx_query", query_);
        f.number("wx_results", static_cast<long long>(results_.size()));
    }

    void onAppear() override { list_.reload(); }

    void layout() override {
        core::Rect area = contentRect();
        field_.frame = {m::kScreenMargin, area.y + 4, area.w - 2 * m::kScreenMargin, m::kTextFieldHeight};
        int top = field_.frame.bottom() + 4;
        scroll_.frame = {area.x, top, area.w, area.bottom() - top};
    }

    void tick(uint32_t) override {
        // The located city's name arrives with the first forecast.
        if (uint32_t seen = wx::version(); seen != seen_) {
            seen_ = seen;
            list_.reload();
        }
    }

private:
    enum class Search : uint8_t { Idle, Searching, Results, Empty, Failed };

    SearchField field_;
    ui::ScrollView scroll_;
    ui::ListView list_;
    std::string query_;
    Search search_ = Search::Idle;
    std::vector<wx::Place> results_;
    uint32_t seen_ = wx::version();
    // The search answers later, perhaps after this screen has gone.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    void build(ui::ListBuilder& b) {
        wx::Snapshot snapshot = wx::snapshot();
        b.section();
        b.row({.title = L("我的位置", "My Location"),
               .value = snapshot.automatic && snapshot.hasData ? snapshot.place : std::string(),
               .accessory = ui::Accessory::checkmark(snapshot.automatic),
               .onTap = [this] {
                   wx::useAutomatic();
                   nav()->pop();
               }});
        // The service remembers one chosen city; it stays here while the weather
        // follows the device, to go back to with one tap.
        wx::Place saved;
        saved.name = svc::settings::getString(key::kWeatherCity);
        saved.latitude = std::strtod(svc::settings::getString(key::kWeatherLat).c_str(), nullptr);
        saved.longitude = std::strtod(svc::settings::getString(key::kWeatherLon).c_str(), nullptr);
        if (!saved.name.empty()) {
            b.row({.title = saved.name,
                   .accessory = ui::Accessory::checkmark(!snapshot.automatic),
                   .onTap = [this, saved] { choose(saved); }});
        }

        if (search_ == Search::Idle) return;
        b.section(L("搜索结果", "Results"));
        if (search_ == Search::Searching) {
            b.row({.title = L("正在搜索…", "Searching…"), .accessory = ui::Accessory::spinner()});
        } else if (search_ == Search::Empty) {
            b.row({.title = L("未找到地点", "No places found")});
        } else if (search_ == Search::Failed) {
            b.row({.title = L("搜索失败", "Search failed"),
                   .subtitle = wx::searchFailureHint(),
                   .value = L("轻点重试", "Tap to retry"),
                   .onTap = [this] { search(query_); }});
        }
        for (const wx::Place& place : results_) {
            // "广东 · 中国"; a city that is its own province is not named twice.
            bool named = place.admin1 != place.name && drawable(place.admin1, type::footnote);
            std::string where = named ? place.admin1 : std::string();
            if (!place.country.empty()) where += (where.empty() ? "" : " · ") + place.country;
            b.row({.title = place.name, .value = where, .onTap = [this, place] { choose(place); }});
        }
    }

    void choose(const wx::Place& place) {
        wx::choose(place);
        nav()->pop();
    }

    void edit() {
        ui::TextEntryOptions options;
        options.title = L("搜索地点", "Search Place");
        options.placeholder = wx::searchHint();
        options.text = query_;
        options.returnLabel = L("搜索", "Search");
        options.minLength = 1;
        options.maxLength = 40;
        ui::presentTextEntry(std::move(options), [this, alive = alive_](const std::string& text) {
            if (*alive) search(text);
        });
    }

    void search(const std::string& query) {
        query_ = field_.text = query;
        search_ = Search::Searching;
        results_.clear();
        list_.reload();
        scroll_.scrollTo(0);
        wx::search(query, [this, alive = alive_](bool ok, const std::vector<wx::Place>& places) {
            if (!*alive) return;
            results_ = places;
            search_ = !ok ? Search::Failed : places.empty() ? Search::Empty : Search::Results;
            list_.reload();
        });
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeCities() {
    static bool hooked = false;
    if (!hooked) {
        hooked = true;
        sys::console::addStateHook([](sys::console::Fields& f) {
            if (gCities != nullptr) gCities->describe(f);
        });
    }
    return std::make_unique<CitiesScreen>();
}

}  // namespace app::weather
