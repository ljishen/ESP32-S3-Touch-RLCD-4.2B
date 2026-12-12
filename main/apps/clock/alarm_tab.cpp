#include "apps/clock/alarm_tab.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

#include "apps/clock/format.h"
#include "apps/clock/widgets.h"
#include "core/datetime.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/clock.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "ui/controls/alert.h"
#include "ui/controls/button.h"
#include "ui/controls/control.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/label.h"
#include "ui/controls/list_view.h"
#include "ui/controls/text_entry.h"
#include "ui/controls/time_picker.h"

namespace app::clock {

namespace {

namespace m = ui::metrics;
namespace alarms = svc::alarms;
using alarms::Alarm;

bool same(const Alarm& a, const Alarm& b) {
    return a.id == b.id && a.hour == b.hour && a.minute == b.minute && a.repeat == b.repeat &&
           a.label == b.label && a.enabled == b.enabled && a.snooze == b.snooze;
}

// "07:30,1,31,1,Work": time, enabled, repeat mask, snooze, label.
std::string describeAlarm(const Alarm& a) {
    char text[32];
    std::snprintf(text, sizeof text, "%02d:%02d,%d,%d,%d,", a.hour, a.minute, a.enabled, a.repeat, a.snooze);
    return text + a.label;
}

// Editor geometry, in the sheet's content coordinates.
constexpr int kHeaderHeight = m::kButtonHeight;
constexpr int kPickerY = kHeaderHeight + 2;
constexpr int kPickerHeight = 5 * m::kWheelRowHeight;
// The wheels take the left of the sheet: wide enough for the 12-hour picker's band.
constexpr int kPickerWidth = 208;
constexpr int kRepeatY = kPickerY + kPickerHeight + 2;
constexpr int kDaySize = m::kMinTouchTarget;
constexpr int kDaysY = kRepeatY + 18;
// Fills the tallest sheet there is: m::kSheetMaxHeight less the grabber strip.
constexpr int kEditorHeight = kDaysY + kDaySize + 16;
static_assert(kEditorHeight + m::kSheetHeaderHeight == m::kSheetMaxHeight);

// One day of the week in the repeat row: an ink disc when the alarm repeats on it.
class DayButton : public ui::Control {
public:
    std::string text;
    bool on = false;

    void draw(gfx::Canvas& c) override {
        core::Rect r = bounds();
        if (on) {
            c.fillRoundRect(r, r.h / 2);
        } else {
            c.strokeRoundRect(r, r.h / 2);
        }
        ui::draw::text(c, r, text, gfx::type::headline, gfx::Align::Center, on ? gfx::kPaper : gfx::kInk);
        if (pressed()) c.fillRoundRect(r.inset(1), r.h / 2 - 1, gfx::Paint::invert());
    }
};

}  // namespace

// The sheet's content: Cancel and Save over the time wheels beside the label and
// snooze rows, and the repeat days along the bottom.
class AlarmEditor : public ui::View {
public:
    AlarmEditor(const Alarm* existing, bool use24h)
        : isNew_(existing == nullptr), picker_(use24h),
          heading_(isNew_ ? L("添加闹钟", "Add Alarm") : L("编辑闹钟", "Edit Alarm"), gfx::type::headline,
                   gfx::Align::Center) {
        if (existing != nullptr) {
            draft_ = *existing;
        } else {
            // A new alarm starts from the current time, as the wheels would be left
            // by someone setting "a bit later than now".
            core::DateTime now = svc::clock::local();
            draft_.hour = now.hour;
            draft_.minute = now.minute;
        }
        picker_.setTime(draft_.hour, draft_.minute);
        for (ui::View* v : std::initializer_list<ui::View*>{&cancel_, &heading_, &save_, &picker_, &optionsBox_}) {
            add(v);
        }
        optionsBox_.add(&options_);
        options_.setBottomPadding(0);
        options_.builder = [this](ui::ListBuilder& b) { buildOptions(b); };

        const char* zh[7] = {"一", "二", "三", "四", "五", "六", "日"};
        const char* en[7] = {"M", "T", "W", "T", "F", "S", "S"};
        for (int i = 0; i < 7; ++i) {
            DayButton& day = days_[i];
            day.text = L(zh[i], en[i]);
            day.on = (draft_.repeat >> i & 1) != 0;
            day.onTap = [this, i] {
                draft_.repeat ^= static_cast<uint8_t>(1 << i);
                days_[i].on = (draft_.repeat >> i & 1) != 0;
                invalidate();
            };
            add(&day);
        }
        cancel_.onTap = [this] { sheet->dismiss(); };
        save_.onTap = [this] { save(); };
    }

    ui::Sheet* sheet = nullptr;  // set by whoever presents the editor

    // The alarm as it would be saved now.
    Alarm draft() const {
        Alarm alarm = draft_;
        alarm.hour = picker_.hour();
        alarm.minute = picker_.minute();
        return alarm;
    }

    void layout() override {
        cancel_.frame = {m::kScreenMargin - 8, 0, cancel_.preferredWidth(), kHeaderHeight};
        int saveWidth = save_.preferredWidth();
        save_.frame = {frame.w - m::kScreenMargin - saveWidth, 0, saveWidth, kHeaderHeight};
        heading_.frame = {100, 0, frame.w - 200, kHeaderHeight};
        picker_.frame = {m::kScreenMargin, kPickerY, kPickerWidth, kPickerHeight};

        // The cards are centred on the wheels' height; the list adds its own inset
        // either side, which brings the cards to the screen margin.
        int cards = isNew_ ? 2 * m::kRowHeight : 3 * m::kRowHeight + m::kSectionGap;
        int x = picker_.frame.right();
        optionsBox_.frame = {x, kPickerY + (kPickerHeight - cards) / 2 - m::kListTopPadding, frame.w - x,
                             cards + m::kListTopPadding};
        for (int i = 0; i < 7; ++i) {
            int span = frame.w - 2 * m::kScreenMargin - kDaySize;
            days_[i].frame = {m::kScreenMargin + span * i / 6, kDaysY, kDaySize, kDaySize};
        }
    }

    void draw(gfx::Canvas& c) override {
        std::string repeat = std::string(L("重复", "Repeat")) + "  " + repeatSummary(draft_.repeat);
        ui::draw::text(c, {m::kLargeTitleX, kRepeatY, frame.w - 2 * m::kLargeTitleX, 18}, repeat,
                       gfx::type::footnote);
    }

private:
    bool isNew_;
    Alarm draft_;
    ui::TimePicker picker_;
    ui::Label heading_;
    ui::Button cancel_{L("取消", "Cancel"), ui::Button::Style::Plain};
    ui::Button save_{L("存储", "Save")};
    ui::View optionsBox_;
    ui::ListView options_;
    DayButton days_[7];

    void buildOptions(ui::ListBuilder& b) {
        b.row({.title = L("标签", "Label"),
               .value = draft_.label.empty() ? L("闹钟", "Alarm") : draft_.label,
               .accessory = ui::Accessory::chevron(),
               .onTap = [this] { editLabel(); }});
        b.row({.title = L("稍后提醒", "Snooze"), .accessory = ui::Accessory::toggle(&draft_.snooze)});
        if (isNew_) return;
        b.section();
        b.row({.title = L("删除闹钟", "Delete Alarm"), .destructive = true, .onTap = [this] {
                   alarms::remove(draft_.id);
                   sheet->dismiss();
               }});
    }

    void editLabel() {
        ui::presentTextEntry({.title = L("标签", "Label"),
                              .placeholder = L("闹钟", "Alarm"),
                              .text = draft_.label,
                              .maxLength = alarms::kMaxLabelLength},
                             [this](const std::string& text) {
                                 draft_.label = text;
                                 options_.reload();
                             });
    }

    void save() {
        Alarm alarm = draft();
        alarm.enabled = true;
        if (isNew_ ? alarms::add(alarm) != 0 : alarms::update(alarm)) {
            sheet->dismiss();
            return;
        }
        // The list filled up, or the alarm was deleted, while the sheet was open
        // (the assistant can do both).
        ui::Alert::show(L("无法存储闹钟", "Cannot Save Alarm"),
                        isNew_ ? L("闹钟数量已达上限。", "The alarm list is full.")
                               : L("此闹钟已被删除。", "This alarm no longer exists."));
    }
};

AlarmTab::AlarmTab()
    : ListScreen(L("闹钟", "Alarm")),
      empty_(&gfx::icon::alarm_56, L("没有闹钟", "No Alarms"), L("轻点 + 添加闹钟。", "Tap + to add an alarm.")) {
    list().setBottomPadding(m::kTabBarClearance);
    add(&empty_);
    refresh();
}

AlarmTab::~AlarmTab() {
    // The sheet belongs to the shell and may outlive this screen by its exit
    // animation.
    if (editor_ != nullptr) editor_->sheet->onDismiss = nullptr;
}

void AlarmTab::build(ui::ListBuilder& b) {
    for (const Alarm& alarm : alarms_) {
        int id = alarm.id;
        ui::Accessory accessory;
        if (editing_) {
            auto remove = std::make_unique<ui::IconButton>(&gfx::icon::minus_16, m::kCircleButtonBar, true);
            remove->frame = {0, 0, m::kCircleButtonBar, m::kCircleButtonBar};
            remove->onTap = [this, id] {
                alarms::remove(id);
                refresh();
            };
            accessory = ui::Accessory::custom(std::move(remove));
        } else {
            accessory = ui::Accessory::toggle(alarm.enabled, [id](bool on) { alarms::setEnabled(id, on); });
        }
        b.row({.title = core::formatTimeOfDay(alarm.hour * 60 + alarm.minute, use24h_),
               .subtitle = alarmSubtitle(alarm),
               .accessory = std::move(accessory),
               .onTap = [this, alarm] { openEditor(&alarm); },
               .onDelete = [this, id] {
                   alarms::remove(id);
                   refresh();
               }});
    }
}

void AlarmTab::onAppear() {
    refresh();
}

void AlarmTab::onDisappear() {
    setEditing(false);
}

void AlarmTab::layout() {
    ListScreen::layout();
    int top = largeTitleInset();
    empty_.frame = {0, top, frame.w, kTabBarTop - screenFrame().y - top};
}

void AlarmTab::tick(uint32_t) {
    uint32_t alarmsVersion = alarms::version(), settingsVersion = svc::settings::version();
    if (alarmsVersion == alarmsVersion_ && settingsVersion == settingsVersion_) return;
    // The alarms' version also counts every timer and stopwatch change: redraw only
    // for what this list shows. Any setting may matter (12/24 hours, language).
    std::vector<Alarm> now = alarms::snapshot().alarms;
    bool changed = settingsVersion != settingsVersion_ ||
                   !std::equal(now.begin(), now.end(), alarms_.begin(), alarms_.end(), same);
    alarmsVersion_ = alarmsVersion;
    settingsVersion_ = settingsVersion;
    if (changed) refresh();
}

void AlarmTab::describe(sys::console::Fields& f) const {
    std::string list;
    for (const Alarm& alarm : alarms_) list += (list.empty() ? "" : ";") + describeAlarm(alarm);
    f.text("clock_alarms", list);
    f.flag("clock_editing", editing_);
    f.text("clock_draft", editor_ != nullptr ? describeAlarm(editor_->draft()) : "");
}

void AlarmTab::refresh() {
    alarmsVersion_ = alarms::version();
    settingsVersion_ = svc::settings::version();
    alarms_ = alarms::snapshot().alarms;
    use24h_ = svc::settings::getBool(svc::settings::key::kTime24h);
    if (alarms_.empty()) editing_ = false;
    empty_.hidden = !alarms_.empty();
    syncBar();
    reload();
}

void AlarmTab::syncBar() {
    rightItems.clear();
    rightItems.push_back({&gfx::icon::plus_16, "", [this] { openEditor(nullptr); },
                          alarms_.size() < alarms::kMaxAlarms});
    if (!alarms_.empty()) {
        rightItems.push_back({nullptr, editing_ ? L("完成", "Done") : L("编辑", "Edit"),
                              [this] { setEditing(!editing_); }, true});
    }
    if (onBarChanged) onBarChanged();
}

void AlarmTab::setEditing(bool editing) {
    if (editing == editing_) return;
    editing_ = editing;
    list().closeSwipe();
    syncBar();
    reload();
}

void AlarmTab::openEditor(const Alarm* existing) {
    auto editor = std::make_unique<AlarmEditor>(existing, use24h_);
    editor_ = editor.get();
    ui::Sheet* sheet = sys::modals().presentSheet(std::move(editor), kEditorHeight + m::kSheetHeaderHeight);
    editor_->sheet = sheet;
    sheet->onDismiss = [this] { editor_ = nullptr; };
}

}  // namespace app::clock
