// micro-ecc's options, for its source (forced in by the build, sim/Makefile and
// main/CMakeLists.txt) and for core/p256.cpp, which includes uECC.h: only the
// curve the store signs with, and no compressed points.
#pragma once

#define uECC_SUPPORTS_secp160r1 0
#define uECC_SUPPORTS_secp192r1 0
#define uECC_SUPPORTS_secp224r1 0
#define uECC_SUPPORTS_secp256r1 1
#define uECC_SUPPORTS_secp256k1 0
#define uECC_SUPPORT_COMPRESSED_POINT 0
