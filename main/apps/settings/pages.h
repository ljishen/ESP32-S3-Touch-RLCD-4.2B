// What the Settings screens share: the list page that follows service versions,
// the checkmark list, the picker sheets, and the factory of each screen.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/datetime.h"
#include "ui/controls/list_screen.h"
#include "ui/nav_stack.h"

namespace app::settings {

// A list screen that rebuilds its rows when what they show has changed.
class Page : public ui::ListScreen {
public:
    explicit Page(std::string title, bool largeTitle = false);

    void onAppear() override;
    void tick(uint32_t nowMs) override;

protected:
    // Sum of the version counters of everything the rows show.
    virtual uint32_t stamp() const;
    // stamp() moved while the page was visible.
    virtual void changed() { reload(); }
    // Call after a change the page made itself and already shows: a reload would
    // replace the control under the finger (the volume slider).
    void absorb() { seen_ = stamp(); }
    // A row with a chevron that pushes the screen `make` returns.
    ui::Row link(const gfx::Bitmap* icon, std::string title, std::string value,
                 std::function<std::unique_ptr<ui::Screen>()> make);
    // The same, to the page of a route (kPages in root.cpp). The root and General
    // link this way, so every page they lead to has a route the assistant can open.
    ui::Row link(const gfx::Bitmap* icon, std::string title, std::string value, const char* route);

private:
    uint32_t seen_ = 0;
};

std::unique_ptr<ui::Screen> makeWifi();
std::unique_ptr<ui::Screen> makeSounds();
std::unique_ptr<ui::Screen> makeFocus();
std::unique_ptr<ui::Screen> makeDisplay();
std::unique_ptr<ui::Screen> makeAssistant();
std::unique_ptr<ui::Screen> makeWeather();
std::unique_ptr<ui::Screen> makeBattery();
std::unique_ptr<ui::Screen> makeGeneral();
std::unique_ptr<ui::Screen> makeAbout();
std::unique_ptr<ui::Screen> makeUpdate();
std::unique_ptr<ui::Screen> makeDateTime();
std::unique_ptr<ui::Screen> makeLanguage();
std::unique_ptr<ui::Screen> makeStorage();
std::unique_ptr<ui::Screen> makeReset();
// The page of a route, null for an unknown one.
std::unique_ptr<ui::Screen> makePage(const char* route);
// Moves StandBy to a page and face, and stores them.
void setStandBy(int page, int face);

// Whether `screen` is the Language & Region page.
bool isLanguagePage(const ui::Screen* screen);

// One card of options with a checkmark on the selected one. `pick` stores the
// choice; the screen stays, as the user may want to see it take effect.
struct Choice {
    std::string title;
    std::string value{};
};
std::unique_ptr<ui::Screen> makeChoices(std::string title, std::vector<Choice> options,
                                        std::function<int()> selected, std::function<void(int)> pick,
                                        std::string footer = {});

// Bottom sheets with wheels. `onChange` runs each time the wheels settle on a new
// value, so the setting follows the wheels; "Done" only closes the sheet.
void presentTimeSheet(std::string title, int minutes, std::function<void(int minutes)> onChange);
void presentDateSheet(std::string title, const core::DateTime& date,
                      std::function<void(int year, int month, int day)> onChange);

// Combines counters into one stamp. Version counters only grow, so their sum is a
// fine stamp; svc::clock::minuteTick() also moves backwards (the clock is set an
// hour ahead, then a minute back), and a sum would let that cancel a version bump.
// Scaled by about 2^32/phi, whose small multiples stay far from 0 mod 2^32: `a`
// moving a little never matches `b` moving a little.
constexpr uint32_t mixStamp(uint32_t a, uint32_t b) {
    return a * 2654435761u + b;
}
// One version on and one minute back: an xor of the two cancelled out here.
static_assert(mixStamp(2, 8) != mixStamp(3, 7));

// "开" / "On".
const char* onOff(bool on);
bool use24h();

}  // namespace app::settings
