// ECDSA signature check on NIST P-256 (secp256r1), with micro-ecc
// (third_party/micro-ecc). The store checks its catalog's signature with it.
#pragma once

#include <array>
#include <cstdint>

namespace core::p256 {

// The uncompressed public point: 0x04, then X and Y, 32 bytes each, big-endian.
using PublicKey = std::array<uint8_t, 65>;
// r, then s, 32 bytes each, big-endian (not DER).
using Signature = std::array<uint8_t, 64>;

// True when `signature` was made by the private half of `key` over `digest`,
// the SHA-256 of the message.
bool verify(const PublicKey& key, const std::array<uint8_t, 32>& digest, const Signature& signature);

}  // namespace core::p256
