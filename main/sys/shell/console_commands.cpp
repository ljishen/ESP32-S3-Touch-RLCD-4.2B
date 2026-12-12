// The shell's part of the debug console: see ARCHITECTURE.md, "Debug console".
#include <string>
#include <string_view>

#include "core/datetime.h"
#include "svc/alarms.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "sys/shell/parts.h"
#include "sys/shell/shell.h"
#include "ui/controls/list_screen.h"

namespace sys::shell {

namespace {

using console::Args;
using console::Writer;

// Everything from args[from] on, as typed apart from runs of blanks.
std::string joined(const Args& args, size_t from) {
    std::string text;
    for (size_t i = from; i < args.size(); ++i) {
        if (!text.empty()) text += ' ';
        text += args[i];
    }
    return text;
}

// The list on the foreground app's top screen (Settings, Music, an installed app), or null.
ui::ListScreen* appList() {
    ui::Screen* screen = appScreen();
    if (screen == nullptr) return nullptr;
    screen->layoutIfNeeded();  // the whole screen: a TabScreen places its tabs
    return screen->listScreen();
}

// `row TITLE` (or `row #INDEX`) scrolls that row into view, clear of whatever
// floats over the list's bottom padding (a tab bar), and answers "OK at X Y", its
// centre, so a scenario can tap rows by name.
void cmdRow(const Args& args, Writer& out) {
    ui::ListScreen* screen = appList();
    std::string title = joined(args, 1);
    if (screen == nullptr || title.empty()) {
        out.line("ERR usage: row TITLE | #INDEX (with a list on screen)");
        return;
    }
    ui::ListView& list = screen->list();
    int index = -1;
    if (title[0] == '#') console::parseInt(std::string_view(title).substr(1), index);
    for (size_t i = 0; i < list.rowCount(); ++i) {
        if (index >= 0 ? static_cast<int>(i) != index : list.row(i).title != title) continue;
        core::Rect frame = list.rowFrame(i);
        screen->scroll().reveal(frame.y - 8, frame.h + 16 + list.bottomPadding(), false);
        core::Point centre = list.toScreen({frame.midX(), frame.midY()});
        out.line("OK at " + std::to_string(centre.x) + " " + std::to_string(centre.y));
        return;
    }
    out.line("ERR no row titled " + title);
}

// `rows` lists the rows on screen as "title=value|...", with [on] or [off] after
// a switch and [x] after a checked row.
void cmdRows(const Args&, Writer& out) {
    ui::ListScreen* screen = appList();
    if (screen == nullptr) {
        out.line("ERR no list on screen");
        return;
    }
    std::string text;
    ui::ListView& list = screen->list();
    for (size_t i = 0; i < list.rowCount(); ++i) {
        const ui::Row& row = list.row(i);
        if (i > 0) text += '|';
        text += row.title + "=" + row.value;
        if (row.accessory.kind == ui::Accessory::Kind::Switch) text += row.accessory.on ? "[on]" : "[off]";
        if (row.accessory.kind == ui::Accessory::Kind::Checkmark && row.accessory.on) text += "[x]";
    }
    out.line("OK " + text);
}

void cmdOpen(const Args& args, Writer& out) {
    std::string id = args.size() > 1 ? std::string(args[1]) : "";
    std::string route = args.size() > 2 ? std::string(args[2]) : "";
    out.line(openApp(id.c_str(), route.c_str()) ? "OK" : "ERR usage: open APP-ID [ROUTE]");
}

// The settings service converts text for numeric keys, so no types are needed here.
void cmdSet(const Args& args, Writer& out) {
    if (args.size() < 3) {
        out.line("ERR usage: set KEY VALUE");
        return;
    }
    std::string key(args[1]), value = joined(args, 2);
    if (value == "true" || value == "false") {
        svc::settings::setBool(key.c_str(), value == "true");
    } else {
        svc::settings::setString(key.c_str(), value);
    }
    out.line("OK");
}

void cmdGet(const Args& args, Writer& out) {
    if (args.size() != 2) {
        out.line("ERR usage: get KEY");
        return;
    }
    out.line("OK " + svc::settings::getString(std::string(args[1]).c_str()));
}

void cmdInject(const Args& args, Writer& out) {
    std::string what = args.size() > 1 ? std::string(args[1]) : "";
    if (what == "banner" && args.size() > 2) {
        // inject banner [critical] [icon=NAME] TITLE|MESSAGE
        svc::notify::Banner banner;
        banner.icon = "bell";
        size_t from = 2;
        if (args[from] == "critical") {
            banner.critical = true;
            ++from;
        }
        if (from < args.size() && args[from].substr(0, 5) == "icon=") banner.icon = args[from++].substr(5);
        std::string text = joined(args, from);
        size_t bar = text.find('|');
        banner.title = text.substr(0, bar);
        if (bar != std::string::npos) banner.message = text.substr(bar + 1);
        svc::notify::post(std::move(banner));
        out.line("OK");
    } else if (what == "ring" && args.size() == 3 && args[2] == "timer") {
        // The real thing, as short as it goes: the caller waits it out.
        svc::alarms::timer::start(1);
        out.line("OK 1200");
    } else if (what == "ring" && args.size() == 3 && args[2] == "alarm") {
        // An alarm for the coming minute, which stays in the list (switched off) afterwards.
        core::DateTime now = svc::clock::local();
        core::DateTime next = core::toCivil(core::fromCivil(now) + 60);
        svc::alarms::Alarm alarm;
        alarm.hour = next.hour;
        alarm.minute = next.minute;
        alarm.label = "Test";
        if (svc::alarms::add(alarm) == 0) {
            out.line("ERR the alarm list is full");
        } else {
            out.line("OK " + std::to_string((60 - now.second) * 1000 + 1200));
        }
    } else if (int value = 0; what == "timer" && args.size() == 3 && console::parseInt(args[2], value) && value > 0) {
        svc::alarms::timer::start(static_cast<uint32_t>(value));
        out.line("OK");
    } else if (what == "alarm" && args.size() == 3 && console::parseInt(args[2], value) && value > 0) {
        // An enabled alarm VALUE minutes from now, to be seen and not waited for.
        core::DateTime at = core::toCivil(core::fromCivil(svc::clock::local()) + value * 60);
        svc::alarms::Alarm alarm;
        alarm.hour = at.hour;
        alarm.minute = at.minute;
        out.line(svc::alarms::add(alarm) != 0 ? "OK" : "ERR the alarm list is full");
    } else if (what == "radio") {
        svc::audio::playStation(0);
        out.line("OK");
    } else {
        out.line("ERR usage: inject banner [critical] [icon=NAME] TITLE|MESSAGE, inject ring alarm|timer, "
                 "inject timer SECONDS, inject alarm MINUTES, inject radio");
    }
}

}  // namespace

void registerConsole() {
    console::registerCommand("open", cmdOpen);
    console::registerCommand("home", [](const Args&, Writer& out) {
        showHome();
        out.line("OK");
    });
    console::registerCommand("standby", [](const Args& args, Writer& out) {
        // standby [PAGE [FACE]]
        int page = -1, face = -1;
        if (args.size() > 1 && !console::parseInt(args[1], page)) page = -1;
        if (args.size() > 2 && !console::parseInt(args[2], face)) face = -1;
        if (page >= 0) setStandByPage(page, face);
        showStandBy();
        out.line("OK");
    });
    console::registerCommand("cc", [](const Args&, Writer& out) {
        toggleControlCenter();
        out.line("OK");
    });
    console::registerCommand("assistant", [](const Args&, Writer& out) {
        summonAssistant();
        out.line("OK");
    });
    console::registerCommand("set", cmdSet);
    console::registerCommand("get", cmdGet);
    console::registerCommand("inject", cmdInject);
    console::registerCommand("row", cmdRow);
    console::registerCommand("rows", cmdRows);
    console::addStateHook(describe);
}

}  // namespace sys::shell
