// The Alarm tab: the list of alarms, and the sheet that adds or edits one.
#pragma once

#include <functional>
#include <vector>

#include "svc/alarms.h"
#include "sys/console.h"
#include "ui/controls/empty_state.h"
#include "ui/controls/list_screen.h"

namespace app::clock {

class AlarmEditor;

class AlarmTab : public ui::ListScreen {
public:
    AlarmTab();
    ~AlarmTab() override;

    // The bar items changed (Edit / Done, + at the limit): the tab screen that
    // mirrors them must copy them again.
    std::function<void()> onBarChanged;

    void build(ui::ListBuilder& b) override;
    void onAppear() override;
    void onDisappear() override;
    void layout() override;
    void tick(uint32_t nowMs) override;

    void describe(sys::console::Fields& f) const;  // for the console's `state`

private:
    std::vector<svc::alarms::Alarm> alarms_;
    uint32_t alarmsVersion_ = 0;
    uint32_t settingsVersion_ = 0;
    bool use24h_ = true;
    bool editing_ = false;  // rows show a delete button instead of the switch
    ui::EmptyState empty_;
    AlarmEditor* editor_ = nullptr;  // while its sheet is up

    void refresh();
    void syncBar();
    void setEditing(bool editing);
    void openEditor(const svc::alarms::Alarm* existing);
};

}  // namespace app::clock
