// Display: appearance, what StandBy shows, and the auto-lock interval.
#include <algorithm>
#include <iterator>

#include "apps/settings/format.h"
#include "apps/settings/pages.h"
#include "core/l10n.h"
#include "svc/photos.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "sys/shell/shell.h"

namespace app::settings {

namespace {

namespace key = svc::settings::key;

constexpr int kLockSeconds[] = {30, 60, 120, 300, 0};

const char* pageName(int page) {
    switch (page) {
        case 1: return L("时钟", "Clock");
        case 2: return L("照片", "Photo");
        default: return L("小组件", "Widgets");
    }
}

const char* faceName(int face) {
    switch (face) {
        case 1: return L("指针", "Analog");
        case 2: return L("世界时钟", "World");
        default: return L("数字", "Digital");
    }
}

std::unique_ptr<ui::Screen> makePhotoChoices() {
    std::vector<Choice> options;
    int count = svc::photos::count();
    for (int i = 0; i < count; ++i) {
        auto item = svc::photos::item(i);
        options.push_back({item.title, item.kind == svc::photos::Kind::Card ? L("存储卡", "Card") : ""});
    }
    return makeChoices(
        L("照片", "Photo"), std::move(options), [] { return svc::photos::standbyIndex(); },
        [](int index) { svc::settings::setString(key::kStandbyPhoto, svc::photos::item(index).id); },
        L("待机显示的照片页显示这张照片。在“照片”中可以浏览全部照片。",
          "StandBy's photo page shows this picture. Browse them all in Photos."));
}

class DisplayPage : public Page {
public:
    DisplayPage() : Page(L("显示", "Display")) {}

    uint32_t stamp() const override { return svc::settings::version() + svc::photos::version(); }

    void build(ui::ListBuilder& b) override {
        int appearance = svc::settings::getInt(key::kAppearance);
        b.section(L("外观", "Appearance"), L("“自动”在日落后使用深色外观。", "Automatic turns dark after sunset."));
        const char* names[] = {L("浅色", "Light"), L("深色", "Dark"), L("自动", "Automatic")};
        for (int i = 0; i < 3; ++i) {
            b.row({.title = names[i], .accessory = ui::Accessory::checkmark(i == appearance), .onTap = [i] {
                       svc::settings::setInt(key::kAppearance, i);
                   }});
        }

        int page = std::clamp(svc::settings::getInt(key::kStandbyPage), 0, 2);
        int face = std::clamp(svc::settings::getInt(key::kStandbyFace), 0, 2);
        b.section(L("待机显示", "StandBy"));
        b.row(link(nullptr, L("页面", "Page"), pageName(page), [] {
            return makeChoices(
                L("页面", "Page"), {{pageName(0)}, {pageName(1)}, {pageName(2)}},
                [] { return svc::settings::getInt(key::kStandbyPage); },
                [](int index) { setStandBy(index, svc::settings::getInt(key::kStandbyFace)); },
                L("自动锁定后显示此页面。在待机显示上左右轻扫也可以切换。",
                  "Shown after auto-lock. Swiping left or right on StandBy changes it too."));
        }));
        b.row(link(nullptr, L("表盘", "Clock Face"), faceName(face), [] {
            return makeChoices(
                L("表盘", "Clock Face"), {{faceName(0)}, {faceName(1)}, {faceName(2)}},
                [] { return svc::settings::getInt(key::kStandbyFace); },
                [](int index) { setStandBy(svc::settings::getInt(key::kStandbyPage), index); },
                L("时钟页面使用的表盘。在时钟页面上下轻扫也可以切换。",
                  "The face of the clock page. Swiping up or down on it changes it too."));
        }));
        b.row(link(nullptr, L("照片", "Photo"), svc::photos::item(svc::photos::standbyIndex()).title, makePhotoChoices));

        int lock = svc::settings::getInt(key::kAutoLockSec);
        b.section({}, L("无操作达到此时间后回到待机显示。", "Returns to StandBy after this long without a touch."));
        b.row(link(nullptr, L("自动锁定", "Auto-Lock"), autoLockText(lock), [] {
            std::vector<Choice> options;
            for (int seconds : kLockSeconds) options.push_back({autoLockText(seconds)});
            return makeChoices(
                L("自动锁定", "Auto-Lock"), std::move(options),
                [] {
                    int current = svc::settings::getInt(key::kAutoLockSec);
                    return static_cast<int>(std::find(std::begin(kLockSeconds), std::end(kLockSeconds), current) -
                                            std::begin(kLockSeconds));
                },
                [](int index) { svc::settings::setInt(key::kAutoLockSec, kLockSeconds[index]); });
        }));
    }
};

}  // namespace

// StandBy keeps its own position and stores it as the user swipes there; moving it
// from here goes through the shell so the view follows at once. Without a shell
// (tests of the screens alone) the stored values are all there is.
void setStandBy(int page, int face) {
    if (*sys::foregroundApp() != '\0') {
        sys::shell::setStandByPage(page, face);
    } else {
        svc::settings::setInt(svc::settings::key::kStandbyPage, page);
        svc::settings::setInt(svc::settings::key::kStandbyFace, face);
    }
}

std::unique_ptr<ui::Screen> makeDisplay() {
    return std::make_unique<DisplayPage>();
}

}  // namespace app::settings
