// The shell's part of the debug console: see ARCHITECTURE.md, "Debug console".
#include <string>

#include "core/datetime.h"
#include "svc/alarms.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "sys/shell/parts.h"
#include "sys/shell/shell.h"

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
    console::addStateHook(describe);
}

}  // namespace sys::shell
