// Standard base64 (RFC 4648, with padding).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace core {

std::string base64Encode(const uint8_t* data, size_t length);

}  // namespace core
