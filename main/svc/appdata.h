// What installed apps save (rlcd_save, API level 2): one block of bytes per
// app in kAppDataDir/<id>, kept as two files, save-a and save-b. A save is
// written over the older of the two, with a sequence number and a CRC-32, so
// power lost mid-write leaves the other whole. Writes run on a worker, one at
// a time; until one is done, load() returns what was saved last from memory.
// Thread-safe.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace svc::appdata {

inline constexpr const char* kAppDataDir = "/data/appdata";

// Called when the app is opened. Returns its epoch, which moves on at each erase(): a
// running app saves with the one it got here, so an app removed while it runs cannot
// write its data back.
uint32_t open(const std::string& id);
// Measures the room /data has for the app's saves. Blocking, call from a worker,
// before the app first runs: until then save() takes any size.
void measure(const std::string& id);
// Replaces the app's saved data; false, and nothing saved, when `epoch` is
// not the current one or /data had no room for it when the app was opened or
// last saved. A save made while an earlier one is still being written replaces
// it before it is written. A write that fails keeps the data in memory, where
// load() finds it, until the next save is written.
bool save(const std::string& id, std::vector<uint8_t> data, uint32_t epoch);
// The newest data saved. False when there is none.
bool load(const std::string& id, std::vector<uint8_t>& out);
// Deletes the app's data and drops a save not yet written (the store, when it
// removes the app). On the caller's thread.
void erase(const std::string& id);

}  // namespace svc::appdata
