// Clocks, sensors, power and system facilities of the platform.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace hal {

namespace clock {
// Wall clock, UTC seconds since the epoch. 0 until set from the RTC or the network.
int64_t now();
int64_t nowMs();  // the same clock in milliseconds
void set(int64_t utc);
}  // namespace clock

namespace rtc {
// Battery-backed clock, kept in UTC. read() fails if the RTC lost power or holds garbage.
bool read(int64_t& utc);
bool write(int64_t utc);
}  // namespace rtc

namespace climate {
struct Reading {
    float temperatureC;
    float humidityPercent;
};
// Blocking (tens of milliseconds): call from a worker.
bool read(Reading& out);
}  // namespace climate

namespace battery {
// Battery terminal voltage in millivolts, median-filtered. Blocking, call from a worker.
bool readMillivolts(int& out);
// A USB host is sending the board start-of-frame packets, so VBUS is in. False on a
// charger or power bank without data, which nothing on the board can see.
// IDF keeps it as a flag a tick hook clears after about 3 ms without one.
bool usbHost();
}  // namespace battery

namespace sys {
struct Heap {
    size_t internalFree;
};
Heap heap();
// A large buffer that lives as long as the program: PSRAM on the board, so it
// never takes internal RAM. Null when there is no room.
void* allocLarge(size_t bytes);
// A small buffer that a device's DMA reaches: internal RAM on the board, so for a short
// time only. Null when there is no room; std::free gives it back.
void* allocDma(size_t bytes);
[[noreturn]] void reboot();
const char* version();        // e.g. "v1.0.0"
const char* buildDate();      // "YYYY-MM-DD"
const char* model();          // "ESP32-S3-Touch-RLCD-4.2B"
std::string deviceId();       // station MAC, "aa:bb:cc:dd:ee:ff"
void random(void* buffer, size_t length);
// Keeps the CPU out of light sleep while count > 0 (audio, network transfers).
void holdAwake(bool hold);
}  // namespace sys

namespace ota {
// Streams a new application image into the inactive slot.
bool begin(size_t imageSize);            // 0 if unknown
bool write(const void* data, size_t length);
// Closes and validates the written image. `versionOut` receives the version string
// embedded in it. Does not change what boots.
bool finish(std::string& versionOut);
// Makes the finished image the boot target for the next restart.
bool activate();
void abort();
// Marks the running image good so the bootloader does not roll back. Call once
// the system is up.
void confirmRunning();
}  // namespace ota

}  // namespace hal
