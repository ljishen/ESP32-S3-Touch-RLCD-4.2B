// Private to platform/esp32: the pin map and what the board drivers share with
// each other. Portable code never includes this.
#pragma once

#include <cstdint>
#include <string_view>

#include "driver/i2c_master.h"

namespace board {

inline constexpr int kPinLcdMosi = 12;
inline constexpr int kPinLcdSclk = 11;
inline constexpr int kPinLcdDc = 5;
inline constexpr int kPinLcdCs = 40;
inline constexpr int kPinLcdReset = 41;
inline constexpr int kPinI2cSda = 13;
inline constexpr int kPinI2cScl = 14;
inline constexpr int kPinButtonBoot = 0;
inline constexpr int kPinButtonKey = 18;

// The one I2C bus (touch, RTC, climate sensor, audio codecs).
i2c_master_bus_handle_t i2cBus();

// Light sleep isolates pins by default; this keeps a pin driven or pulled as
// configured while asleep.
void keepInSleep(int pin);

void displayInit();
void displayOn();  // waits out the panel's wake-up first; nothing may draw before
void touchInit();
void buttonsInit();
void storageInit();  // NVS and the /data volume
void deviceInit();   // RTC, climate sensor, battery ADC
void audioInit();    // codecs, I2S port and the mixer
void mediaInit();    // the music player's task
void voiceInit();    // wake word and conversation tasks
// Whether the radio sleeps between beacons (wifi.cpp). The player turns that
// off for a station: asleep, the radio hears each packet a beacon late and
// loses some, which a live stream cannot make up for.
void wifiPowerSave(bool on);
// Adds the board's commands to the debug console (diag.cpp).
void registerDiagnostics();
// Writes one line of a console reply to the USB port.
void consoleLine(std::string_view text);

// Diagnostics for the debug console.

// Checks the native framebuffer against the presented frame pixel by pixel.
bool displaySelfTest();

struct TouchStats {
    bool present;          // controller answered at start-up
    uint32_t polls;        // reads of the controller since boot
    uint32_t errors;       // failed reads
    uint32_t lastReadMicros;
    uint32_t maxReadMicros;
};
TouchStats touchStats();

// Failed transfers to the panel since boot.
uint32_t displayErrors();
// The least stack any worker has had left, in bytes.
uint32_t workerStackHeadroom();

struct SleepStats {
    uint32_t count;        // light sleeps since boot
    uint64_t micros;       // time spent in them
};
SleepStats sleepStats();

}  // namespace board
