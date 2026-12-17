// Weather: where the forecast is for (found by IP, or a place the user searches
// for), the temperature unit and the AMap key that makes the search more precise.
#include <cstdlib>

#include "apps/settings/pages.h"
#include "apps/weather/weather.h"
#include "core/l10n.h"
#include "svc/settings.h"
#include "svc/weather.h"
#include "ui/controls/text_entry.h"

namespace app::settings {

namespace {

namespace key = svc::settings::key;
namespace weather = svc::weather;

class WeatherPage : public Page {
public:
    WeatherPage() : Page(L("天气", "Weather")) {}

    uint32_t stamp() const override { return svc::settings::version() + weather::version(); }

    void build(ui::ListBuilder& b) override {
        auto data = weather::snapshot();
        b.section(L("位置", "Location"),
                  data.automatic ? L("根据网络位置自动确定城市。", "The city is found from the network's location.")
                                 : L("轻点地点可以搜索其他地点。", "Tap the place to search for another."));
        b.row({.title = L("自动定位", "Locate Automatically"),
               .accessory = ui::Accessory::toggle(data.automatic, [this](bool on) { setAutomatic(on); })});
        // The data may still be the place's before a change.
        std::string place = !data.automatic ? svc::settings::getString(key::kWeatherCity)
                            : data.placeByIp  ? data.place
                                            : std::string();
        b.row({.title = L("地点", "Place"),
               .value = place.empty() ? data.automatic ? "" : L("未设置", "Not Set") : place,
               .accessory = ui::Accessory::chevron(),
               .onTap = [this] { askCity(); }});

        bool fahrenheit = svc::settings::getBool(key::kFahrenheit);
        b.section(L("温度单位", "Temperature Unit"));
        b.row({.title = L("摄氏度 °C", "Celsius °C"), .accessory = ui::Accessory::checkmark(!fahrenheit), .onTap = [] {
                   svc::settings::setBool(key::kFahrenheit, false);
               }});
        b.row({.title = L("华氏度 °F", "Fahrenheit °F"), .accessory = ui::Accessory::checkmark(fahrenheit), .onTap = [] {
                   svc::settings::setBool(key::kFahrenheit, true);
               }});

        b.section(L("高德地图", "AMap"),
                  L("填写高德 Web 服务 Key 后，用拼音可以搜到国内的地址、小区和区县，比只搜城市更精确；"
                    "但搜不到国外的城市。",
                    "With an AMap Web service key, search finds addresses, estates and districts in China "
                    "from pinyin, for a more precise place, but no cities abroad."));
        b.row({.title = L("高德 Key", "AMap Key"),
               .value = svc::settings::getString(key::kAmapKey).empty() ? L("未填写", "Not Set") : L("已填写", "Set"),
               .accessory = ui::Accessory::chevron(),
               .onTap = [] { askAmapKey(); }});
    }

private:
    static void askAmapKey() {
        ui::presentTextEntry({.title = L("高德 Key", "AMap Key"),
                              .placeholder = L("Web 服务 Key，留空则不用", "Web service key, empty for none"),
                              .text = svc::settings::getString(key::kAmapKey),
                              .secure = true,
                              .maxLength = 64},
                             [](std::string text) {
                                 std::erase(text, ' ');
                                 svc::settings::setString(key::kAmapKey, text);
                             });
    }

    void askCity() { nav()->push(app::weather::makeCities()); }

    // Leaving automatic needs a place: the city chosen before, or a search for one.
    void setAutomatic(bool on) {
        if (on) {
            weather::useAutomatic();
            return;
        }
        weather::Place saved;
        saved.name = svc::settings::getString(key::kWeatherCity);
        std::string latitude = svc::settings::getString(key::kWeatherLat);
        std::string longitude = svc::settings::getString(key::kWeatherLon);
        if (saved.name.empty() || latitude.empty() || longitude.empty()) {
            reload();  // the switch goes back: automatic stays until a city is chosen
            askCity();
            return;
        }
        saved.latitude = std::strtod(latitude.c_str(), nullptr);
        saved.longitude = std::strtod(longitude.c_str(), nullptr);
        weather::choose(saved);
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeWeather() {
    return std::make_unique<WeatherPage>();
}

}  // namespace app::settings
