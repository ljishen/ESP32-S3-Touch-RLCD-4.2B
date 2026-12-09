// SHA-256 (FIPS 180-4), streaming. Used to verify downloaded firmware images.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace core {

class Sha256 {
public:
    Sha256();
    void update(const void* data, size_t length);
    // Completes the hash; the object must not be used afterwards.
    std::array<uint8_t, 32> finish();
    std::string finishHex();  // lowercase

private:
    void compress(const uint8_t* block);

    uint32_t state_[8];
    uint64_t length_ = 0;  // bytes hashed so far
    uint8_t buffer_[64];
};

}  // namespace core
