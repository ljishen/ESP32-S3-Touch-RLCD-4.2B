// Standard base64 (RFC 4648, with padding).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace core {

std::string base64Encode(const uint8_t* data, size_t length);
inline std::string base64Encode(std::string_view bytes) {
    return base64Encode(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}
// Decodes into `out` (replacing it). Whitespace is skipped. Returns false on any
// other character outside the alphabet or on bad padding.
bool base64Decode(std::string_view text, std::string& out);

}  // namespace core
