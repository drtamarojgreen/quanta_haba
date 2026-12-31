// Crypto.h - small, dependency-free SHA-256 and base64url (used for OAuth PKCE).
#ifndef HABA_CRYPTO_H
#define HABA_CRYPTO_H

#include <string>

namespace Crypto {
// Raw 32-byte SHA-256 digest of `input` (FIPS 180-4).
std::string sha256(const std::string& input);
// Lower-case hex helper (tests/diagnostics).
std::string toHex(const std::string& bytes);
// RFC 4648 base64url without padding (as required by RFC 7636 PKCE).
std::string base64UrlEncode(const std::string& input);
}

#endif
