#include "core/p256.h"

#include "core/uecc_config.h"
#include "uECC.h"

namespace core::p256 {

bool verify(const PublicKey& key, const std::array<uint8_t, 32>& digest, const Signature& signature) {
    if (key[0] != 0x04) return false;
    const uECC_Curve curve = uECC_secp256r1();
    // micro-ecc takes the point without its 0x04 prefix.
    if (uECC_valid_public_key(key.data() + 1, curve) == 0) return false;
    return uECC_verify(key.data() + 1, digest.data(), static_cast<unsigned>(digest.size()), signature.data(), curve) != 0;
}

}  // namespace core::p256
