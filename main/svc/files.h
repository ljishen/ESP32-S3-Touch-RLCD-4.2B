// Whole files on /data and /sd, by virtual path (hal::fs). Blocking: from a
// worker, unless the file is small and the caller says why it cannot wait.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace svc::files {

// False when the file is missing, unreadable or longer than `maxBytes`.
bool read(const std::string& path, size_t maxBytes, std::string& out);
bool read(const std::string& path, size_t maxBytes, std::vector<uint8_t>& out);
// Over what is there. False when not all of it was written: power lost here
// leaves a file cut short, so the caller checks what it reads back or writes aside.
bool write(const std::string& path, std::string_view data);
// Deletes a directory and what is in it.
void removeTree(const std::string& dir);

}  // namespace svc::files
