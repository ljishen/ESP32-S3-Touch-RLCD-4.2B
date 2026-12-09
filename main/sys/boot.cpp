#include "sys/boot.h"

#include "svc/alarms.h"
#include "svc/assistant.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/climate.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/notify.h"
#include "svc/photos.h"
#include "svc/settings.h"
#include "svc/update.h"
#include "svc/weather.h"
#include "sys/shell/shell.h"

namespace sys {

void boot() {
    // Settings first: every other service reads them. Clock before anything that
    // schedules by wall time; network before the services that fetch; audio before
    // alarms (which ring through it); the assistant last, it uses them all.
    svc::settings::begin();
    svc::clock::begin();
    svc::notify::begin();
    svc::battery::begin();
    svc::climate::begin();
    svc::network::begin();
    svc::weather::begin();
    svc::update::begin();
    svc::audio::begin();
    svc::alarms::begin();
    svc::photos::begin();
    svc::assistant::begin();

    shell::create();
    shell::registerConsole();
}

}  // namespace sys
